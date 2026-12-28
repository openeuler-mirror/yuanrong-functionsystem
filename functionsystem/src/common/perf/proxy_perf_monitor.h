/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef COMMON_PERF_PROXY_PERF_MONITOR_H
#define COMMON_PERF_PROXY_PERF_MONITOR_H

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace functionsystem {

class ProxyPerfMonitor {
public:
    enum class CreateStage : int {
        kGrpcStart = 0,
        kGrpcScheduleStart,
        kGrpcScheduleRsp,
        kGrpcReadyRsp,
        kScheduleEnter,
        kContinueSchedule,
        kAuthorizeEnter,
        kAffinityEnter,
        kCreateInstanceEnter,
        kDispatchScheduleEnter,
        kConfirmEnter,
        kTryDispatchEnter,
        kDeployEnter,
        kDeployDone,
        kReadinessEnter,
        kReadinessDone,
        kInitRuntimeEnter,
        kInitCallSend,
        kInitCallAck,
        kCallResultReceived,
        kRunningTransitionStart,
        kRunningTransitionDone,
        kReadyNotify,
        kGrpcEnd,
        kCount
    };

    static void Enable(bool enable)
    {
        enabled_.store(enable, std::memory_order_release);
    }

    static bool Enabled()
    {
        return enabled_.load(std::memory_order_relaxed);
    }

    static void BeginCreate(const std::string &requestID)
    {
        if (!Enabled() || requestID.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t now = NowNs();
        auto iter = EnsureRequestLocked(requestID, now);
        if (iter == active_.end()) {
            return;
        }
        if (iter->second.marks[Index(CreateStage::kGrpcStart)] == 0) {
            iter->second.marks[Index(CreateStage::kGrpcStart)] = now;
        }
    }

    static void EnsureCreate(const std::string &requestID)
    {
        if (!Enabled() || requestID.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        (void)EnsureRequestLocked(requestID, NowNs());
    }

    static void FinishActorCreate(const std::string &requestID, bool success)
    {
        if (!Enabled() || requestID.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        auto iter = active_.find(requestID);
        if (iter == active_.end() || iter->second.marks[Index(CreateStage::kGrpcStart)] != 0) {
            return;
        }
        FinishRequest(iter, success);
    }

    static void Mark(const std::string &requestID, CreateStage stage)
    {
        if (!Enabled() || requestID.empty() || static_cast<int>(stage) < 0
            || static_cast<size_t>(stage) >= static_cast<size_t>(CreateStage::kCount)) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        auto iter = active_.find(requestID);
        if (iter == active_.end()) {
            return;
        }
        iter->second.marks[Index(stage)] = NowNs();
    }

    static void FinishCreate(const std::string &requestID, bool success)
    {
        if (!Enabled() || requestID.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        auto iter = active_.find(requestID);
        if (iter == active_.end()) {
            return;
        }
        FinishRequest(iter, success);
    }

    static void RecordOp(const std::string &name, uint64_t durationUs, bool success)
    {
        if (!Enabled()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        auto &stats = ops_[name];
        ++stats.count;
        stats.sumUs += durationUs;
        if (!success) {
            ++stats.failed;
        }
        if (stats.samplesUs.size() < MAX_SAMPLES) {
            stats.samplesUs.push_back(durationUs);
        }
    }

    static void Increment(const std::string &name, uint64_t value = 1)
    {
        if (!Enabled()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        counters_[name] += value;
    }

    static std::string DumpAndReset()
    {
        StageWindow window;
        uint64_t completed = 0;
        uint64_t failed = 0;
        std::unordered_map<std::string, OpStats> ops;
        std::unordered_map<std::string, uint64_t> counters;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            PruneStaleLocked(NowNs());
            window.swap(window_);
            completed = completed_;
            failed = failed_;
            completed_ = 0;
            failed_ = 0;
            ops.swap(ops_);
            counters.swap(counters_);
        }
        std::ostringstream out;
        out << "completed=" << completed << ",failed=" << failed;
        const auto &stages = Stages();
        for (size_t i = 0; i < stages.size(); ++i) {
            const auto &stage = stages[i];
            const auto &samples = window[i];
            if (samples.empty()) {
                continue;
            }
            out << "|" << stage.name << ":n=" << samples.size() << ",avg_us=" << Average(samples)
                << ",p50_us=" << Percentile(samples, 0.50) << ",p95_us=" << Percentile(samples, 0.95)
                << ",p99_us=" << Percentile(samples, 0.99);
        }
        for (const auto &entry : ops) {
            const auto &stats = entry.second;
            if (stats.count == 0) {
                continue;
            }
            out << "|op_" << entry.first << ":n=" << stats.count << ",fail=" << stats.failed
                << ",avg_us=" << stats.sumUs / stats.count << ",p99_us=" << Percentile(stats.samplesUs, 0.99);
        }
        for (const auto &entry : counters) {
            if (entry.second == 0) {
                continue;
            }
            out << "|counter_" << entry.first << "=" << entry.second;
        }
        return out.str();
    }

private:
    static constexpr uint64_t NS_PER_US = 1000;
    static constexpr size_t MAX_SAMPLES = 50000;
    static constexpr size_t STAGE_COUNT = 23;
    static constexpr size_t MAX_ACTIVE_REQUESTS = 10000;
    static constexpr uint64_t REQUEST_TTL_NS = 300ULL * 1000ULL * 1000ULL * 1000ULL;
    using StageWindow = std::array<std::vector<uint64_t>, STAGE_COUNT>;

    struct RequestContext {
        uint64_t createdNs = 0;
        std::array<uint64_t, static_cast<size_t>(CreateStage::kCount)> marks{};
    };

    struct StagePair {
        const char *name;
        CreateStage from;
        CreateStage to;
    };

    struct OpStats {
        uint64_t count = 0;
        uint64_t failed = 0;
        uint64_t sumUs = 0;
        std::vector<uint64_t> samplesUs;
    };

    static std::unordered_map<std::string, RequestContext>::iterator EnsureRequestLocked(const std::string &requestID,
                                                                                         uint64_t nowNs)
    {
        if (active_.size() >= MAX_ACTIVE_REQUESTS) {
            PruneStaleLocked(nowNs);
            while (active_.size() >= MAX_ACTIVE_REQUESTS) {
                auto oldest = active_.begin();
                for (auto it = active_.begin(); it != active_.end(); ++it) {
                    if (it->second.createdNs < oldest->second.createdNs) {
                        oldest = it;
                    }
                }
                active_.erase(oldest);
            }
        }
        auto [iter, inserted] = active_.try_emplace(requestID);
        if (inserted) {
            iter->second.createdNs = nowNs;
        }
        return iter;
    }

    static void PruneStaleLocked(uint64_t nowNs)
    {
        for (auto it = active_.begin(); it != active_.end();) {
            if (it->second.createdNs == 0 || nowNs < it->second.createdNs
                || nowNs - it->second.createdNs > REQUEST_TTL_NS) {
                it = active_.erase(it);
            } else {
                ++it;
            }
        }
    }

    static void FinishRequest(std::unordered_map<std::string, RequestContext>::iterator iter, bool success)
    {
        auto marks = iter->second.marks;
        active_.erase(iter);
        if (marks[Index(CreateStage::kGrpcEnd)] == 0) {
            marks[Index(CreateStage::kGrpcEnd)] = NowNs();
        }
        if (!success) {
            ++failed_;
        }
        ++completed_;
        const auto &stages = Stages();
        for (size_t i = 0; i < stages.size(); ++i) {
            const auto &stage = stages[i];
            const uint64_t start = marks[Index(stage.from)];
            const uint64_t end = marks[Index(stage.to)];
            if (start == 0 || end == 0 || end < start) {
                continue;
            }
            if (window_[i].size() < MAX_SAMPLES) {
                window_[i].push_back((end - start) / NS_PER_US);
            }
        }
    }

    static constexpr size_t Index(CreateStage stage)
    {
        return static_cast<size_t>(static_cast<int>(stage));
    }

    static uint64_t NowNs()
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }

    static const std::array<StagePair, STAGE_COUNT> &Stages()
    {
        static const std::array<StagePair, STAGE_COUNT> stages = { {
            { "grpc_dispatch", CreateStage::kGrpcStart, CreateStage::kGrpcScheduleStart },
            { "gateway_schedule", CreateStage::kGrpcScheduleStart, CreateStage::kGrpcScheduleRsp },
            { "gateway_wait_ready", CreateStage::kGrpcScheduleRsp, CreateStage::kGrpcReadyRsp },
            { "gateway_response", CreateStage::kGrpcReadyRsp, CreateStage::kGrpcEnd },
            { "queue_to_schedule", CreateStage::kGrpcStart, CreateStage::kScheduleEnter },
            { "get_meta", CreateStage::kScheduleEnter, CreateStage::kContinueSchedule },
            { "authorize", CreateStage::kContinueSchedule, CreateStage::kAuthorizeEnter },
            { "affinity", CreateStage::kAuthorizeEnter, CreateStage::kAffinityEnter },
            { "create_instance", CreateStage::kAffinityEnter, CreateStage::kCreateInstanceEnter },
            { "dispatch_schedule", CreateStage::kCreateInstanceEnter, CreateStage::kDispatchScheduleEnter },
            { "schedule_decision", CreateStage::kDispatchScheduleEnter, CreateStage::kConfirmEnter },
            { "confirm_dispatch", CreateStage::kConfirmEnter, CreateStage::kTryDispatchEnter },
            { "creating_transition", CreateStage::kTryDispatchEnter, CreateStage::kDeployEnter },
            { "deploy_rpc", CreateStage::kDeployEnter, CreateStage::kDeployDone },
            { "readiness_connect", CreateStage::kDeployDone, CreateStage::kReadinessEnter },
            { "readiness_hb", CreateStage::kReadinessEnter, CreateStage::kReadinessDone },
            { "init_runtime", CreateStage::kReadinessDone, CreateStage::kInitRuntimeEnter },
            { "init_call_ack", CreateStage::kInitRuntimeEnter, CreateStage::kInitCallAck },
            { "init_call_result", CreateStage::kInitCallAck, CreateStage::kCallResultReceived },
            { "running_transition", CreateStage::kCallResultReceived, CreateStage::kRunningTransitionDone },
            { "transition_to_ready", CreateStage::kRunningTransitionDone, CreateStage::kReadyNotify },
            { "ready_to_grpc_end", CreateStage::kReadyNotify, CreateStage::kGrpcEnd },
            { "proxy_total", CreateStage::kGrpcStart, CreateStage::kGrpcEnd },
        } };
        return stages;
    }

    static uint64_t Percentile(std::vector<uint64_t> samples, double ratio)
    {
        if (samples.empty()) {
            return 0;
        }
        std::sort(samples.begin(), samples.end());
        const double pos = static_cast<double>(samples.size() - 1) * ratio;
        return samples[static_cast<size_t>(pos + 0.5)];
    }

    static uint64_t Average(const std::vector<uint64_t> &samples)
    {
        if (samples.empty()) {
            return 0;
        }
        uint64_t sum = 0;
        for (uint64_t value : samples) {
            sum += value;
        }
        return sum / samples.size();
    }

    inline static std::atomic<bool> enabled_{ false };
    inline static std::mutex mutex_;
    inline static std::unordered_map<std::string, RequestContext> active_;
    inline static StageWindow window_;
    inline static uint64_t completed_{ 0 };
    inline static uint64_t failed_{ 0 };
    inline static std::unordered_map<std::string, OpStats> ops_;
    inline static std::unordered_map<std::string, uint64_t> counters_;
};

}  // namespace functionsystem

#endif  // COMMON_PERF_PROXY_PERF_MONITOR_H
