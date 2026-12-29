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

#include "actor/actorperf.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <vector>

namespace litebus {
namespace {

constexpr size_t MAX_SAMPLES_PER_KEY = 50000;
constexpr size_t MAX_REPORT_KEYS = 40;

struct ActorStats {
    uint64_t count = 0;
    uint64_t waitSumUs = 0;
    uint64_t execSumUs = 0;
    uint64_t depthSum = 0;
    uint64_t maxDepth = 0;
    std::vector<uint64_t> waitSamplesUs;
    std::vector<uint64_t> execSamplesUs;
};

std::atomic<bool> g_enabled{ false };
std::mutex g_mutex;
std::unordered_map<std::string, ActorStats> g_stats;

uint64_t Percentile(std::vector<uint64_t> samples, double ratio)
{
    if (samples.empty()) {
        return 0;
    }
    std::sort(samples.begin(), samples.end());
    const double pos = static_cast<double>(samples.size() - 1) * ratio;
    return samples[static_cast<size_t>(pos + 0.5)];
}

}  // namespace

void ActorPerfMonitor::Enable(bool enable)
{
    g_enabled.store(enable, std::memory_order_release);
}

bool ActorPerfMonitor::Enabled()
{
    return g_enabled.load(std::memory_order_relaxed);
}

void ActorPerfMonitor::Record(const std::string &actor, const std::string &message, uint64_t waitUs, uint64_t execUs,
                              uint64_t depth)
{
    if (!Enabled()) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    auto &stats = g_stats[actor + "|" + message];
    ++stats.count;
    stats.waitSumUs += waitUs;
    stats.execSumUs += execUs;
    stats.depthSum += depth;
    stats.maxDepth = std::max(stats.maxDepth, depth);
    if (stats.waitSamplesUs.size() < MAX_SAMPLES_PER_KEY) {
        stats.waitSamplesUs.push_back(waitUs);
        stats.execSamplesUs.push_back(execUs);
    }
}

std::string ActorPerfMonitor::DumpAndReset()
{
    std::unordered_map<std::string, ActorStats> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        snapshot.swap(g_stats);
    }
    if (snapshot.empty()) {
        return "empty";
    }
    std::vector<std::pair<std::string, ActorStats *>> ordered;
    ordered.reserve(snapshot.size());
    for (auto &entry : snapshot) {
        ordered.emplace_back(entry.first, &entry.second);
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto &left, const auto &right) {
        return left.second->count > right.second->count;
    });
    std::ostringstream out;
    size_t emitted = 0;
    for (const auto &entry : ordered) {
        if (emitted >= MAX_REPORT_KEYS) {
            break;
        }
        const auto &stats = *entry.second;
        out << (emitted == 0 ? "" : ";") << entry.first << ":count=" << stats.count
            << ",wait_avg_us=" << stats.waitSumUs / stats.count
            << ",wait_p50_us=" << Percentile(stats.waitSamplesUs, 0.50)
            << ",wait_p95_us=" << Percentile(stats.waitSamplesUs, 0.95)
            << ",wait_p99_us=" << Percentile(stats.waitSamplesUs, 0.99)
            << ",exec_avg_us=" << stats.execSumUs / stats.count
            << ",exec_p50_us=" << Percentile(stats.execSamplesUs, 0.50)
            << ",exec_p99_us=" << Percentile(stats.execSamplesUs, 0.99)
            << ",depth_avg=" << stats.depthSum / stats.count << ",depth_max=" << stats.maxDepth;
        ++emitted;
    }
    return out.str();
}

}  // namespace litebus
