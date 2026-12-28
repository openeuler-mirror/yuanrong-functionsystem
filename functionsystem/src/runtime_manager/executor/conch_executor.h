/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef RUNTIME_MANAGER_EXECUTOR_CONCH_EXECUTOR_H
#define RUNTIME_MANAGER_EXECUTOR_CONCH_EXECUTOR_H

#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common/proto/pb/message_pb.h"
#include "common/proto/pb/posix/sandbox_api.grpc.pb.h"
#include "common/status/status.h"
#include "config/build.h"
#include "executor.h"
#include "runtime_manager/config/command_builder.h"

namespace functionsystem::runtime_manager {

// ConchExecutor launches Conch microVM sandboxes through the conchd control-plane HTTP API
// served over a local Unix socket (--conch_socket_path, default /var/run/conch/conchd.sock;
// endpoints /api/v1/sandboxes per the Conch "Sandbox HTTP API" reference). The create body is
// conchd's flat schema (template_name / vcpu_num / vcpu_max / ram_mb / env / volumeMounts /
// network); errors follow conchd's unified {"status":"error","code":...,"error":...} model.
// The in-guest runtime (RRT) is started through the conch-init Agent API (Connect RPC on
// :4064, conch-init-token auth) instead of the removed jiuwenbox exec_background endpoint.
class ConchExecutor : public Executor {
public:
    explicit ConchExecutor(const std::string &name, const litebus::AID &functionAgentAID);

    ~ConchExecutor() override = default;

    litebus::Future<messages::StartInstanceResponse> StartInstance(
        const std::shared_ptr<messages::StartInstanceRequest> &request, const std::vector<int> &cardIDs) override;

    litebus::Future<Status> StopInstance(const std::shared_ptr<messages::StopInstanceRequest> &request,
                                         bool oomKilled = false) override;

    litebus::Future<messages::SnapshotRuntimeResponse> SnapshotRuntime(
        const std::shared_ptr<messages::SnapshotRuntimeRequest> &request) override;

    std::map<std::string, messages::RuntimeInstanceInfo> GetRuntimeInstanceInfos() override;

    void UpdatePrestartRuntimePromise(pid_t pid) override {};

    void ClearCapability() override
    {
    }

    litebus::Future<messages::UpdateCredResponse> UpdateCredForRuntime(
        const std::shared_ptr<messages::UpdateCredRequest> &request) override;

    litebus::Future<Status> NotifyInstancesDiskUsageExceedLimit(const std::string &description,
                                                                const int limit) override;
    void InitConfig() override;

    bool IsRuntimeActive(const std::string &runtimeID) override;

    litebus::Future<bool> StopAllSandboxes();

protected:
    void Init() override;

    void Finalize() override;

    void InitPrestartRuntimePool() override {};

    void InitVirtualEnvIdleTimeLimit() override {};

private:
    // HTTP-over-UDS transport to conchd (socket from --conch_socket_path)
    void ParseResponse(litebus::Promise<nlohmann::json> promise, std::string response);
    litebus::Future<nlohmann::json> SendRequestToConch(const std::string &method, const std::string &path,
        const nlohmann::json &body = nlohmann::json::object());
    bool SendUdsRequest(int fd, const std::string &httpRequest);
    bool ReceiveUdsResponse(int fd, std::string &response);
    int ConnectUdsSocket(const std::string &socketPath);
    std::string BuildUdsHttpRequest(const std::string &method, const std::string &path, const std::string &body);

    // Build the conchd create-sandbox request body from the instance request plus the
    // intermediate StartRequest (command / envs / code mounts). Flat conchd schema only —
    // unknown fields are rejected by conchd with 400.
    nlohmann::json BuildCreateBody(const std::shared_ptr<messages::StartInstanceRequest> &request,
        const std::shared_ptr<runtime::v1::StartRequest> &start);
    nlohmann::json ParseBindMounts(const std::string &rootfsJson, const std::string &runtimeID);
    bool IsReadonlyMount(const nlohmann::json &mount);
    void BindHostLogDir(const std::string &runtimeID, nlohmann::json &volumeMounts);
    litebus::Future<runtime::v1::StartResponse> CreateSandbox(
        const std::shared_ptr<messages::StartInstanceRequest> &request,
        const std::shared_ptr<runtime::v1::StartRequest> &start);

    // Start the in-guest runtime through the conch-init Agent API (Connect RPC :4064,
    // conch-init-token auth). PoC transport: curl subprocess with --http2-prior-knowledge and
    // Connect streaming envelope framing (0x00 flags + BE32 length + JSON). Readiness is
    // authoritative via the runtime's own proxy MessageStream reconnection, so the PoC only
    // requires successful request delivery (curl exit 0).
    Status StartRrtProcess(const std::string &runtimeID, const std::string &domain, const std::string &token,
        const std::vector<std::string> &command, const std::map<std::string, std::string> &envs);

    litebus::Future<Status> TerminateSandbox(const std::string &runtimeID, const std::string &sandboxID);
    messages::StartInstanceResponse GenSuccessStartInstanceResponse(
        const std::shared_ptr<messages::StartInstanceRequest> &request, const std::string &sandboxID,
        const std::string &sandboxIP);
    litebus::Future<runtime::v1::DeleteResponse> DoDeleteSandbox(
        const std::shared_ptr<runtime::v1::DeleteRequest> &req);
    void CleanupSandboxAfterFailure(const std::string &runtimeID, const std::string &sandboxId,
        bool cleanMappings = false);
    // Erase the runtime's local runtime->sandbox mappings (ID/IP/token/port). Does NOT touch
    // runtimeInstanceInfoMap_.
    void CleanupRuntimeMappings(const std::string &runtimeID);
    litebus::Future<messages::StartInstanceResponse> OnStartInstanceCompleted(
        const std::string &runtimeID, const messages::StartInstanceResponse &response);

    litebus::Future<messages::StartInstanceResponse> StartRuntime(
        const std::shared_ptr<messages::StartInstanceRequest> &request, const std::string &language,
        const Envs &envs, const std::vector<std::string> &args);
    litebus::Future<runtime::v1::StartResponse> StartByRuntimeID(
        const std::shared_ptr<messages::StartInstanceRequest> &request,
        const std::map<std::string, std::string> startRuntimeParams, const std::vector<std::string> &buildArgs,
        const Envs &envs);
    // Resolve the in-guest runtime command: the service slot's bootstrap entrypoint, the
    // language build args, or the python inline fallback; wrapped as "sh -c" when the
    // entrypoint is a shell pipeline rather than an executable path.
    std::vector<std::string> ResolveRuntimeCommand(const std::shared_ptr<messages::StartInstanceRequest> &request,
        const std::map<std::string, std::string> &startRuntimeParams, const std::vector<std::string> &buildArgs);
    // Continuation of StartByRuntimeID after CreateSandbox settles: starts the in-guest
    // RRT through the conch-init Agent API and fails the start (with sandbox cleanup) on
    // delivery errors.
    void OnCreateSandboxForStartCompleted(const std::string &runtimeID, const std::vector<std::string> &command,
        const std::shared_ptr<runtime::v1::StartRequest> &start,
        litebus::Promise<runtime::v1::StartResponse> promise,
        const litebus::Future<runtime::v1::StartResponse> &future);
    void BuildRuntimeCommands(runtime::v1::StartRequest *request, const std::vector<std::string> &buildArgs);
    void SetRequestEnvsAndLogsForStart(runtime::v1::StartRequest *req, const Envs &envs,
        const std::shared_ptr<messages::StartInstanceRequest> &request);

    std::map<std::string, messages::RuntimeInstanceInfo> runtimeInstanceInfoMap_;
    std::map<std::string, std::string> runtime2sandboxID_;
    std::map<std::string, std::string> runtime2sandboxIP_;
    // conchInitAccessToken per create response: credential for the in-guest conch-init
    // Agent API; returned only by create, never by later GETs.
    std::map<std::string, std::string> runtime2conchToken_;
    std::map<std::string, std::string> runtime2portMappings_;
    std::unordered_map<std::string, litebus::Future<messages::StartInstanceResponse>> inProgressStarts_;
    std::unordered_set<std::string> pendingDeletes_;
    litebus::AID functionAgentAID_;
    CommandBuilder cmdBuilder_{ false };
    std::string pkgType_;
};

// ConchExecutorProxy: async wrapper mirroring the other executor proxies.
class ConchExecutorProxy : public ExecutorProxy {
public:
    explicit ConchExecutorProxy(const std::shared_ptr<ConchExecutor> &executor) : ExecutorProxy(executor) {}

    ~ConchExecutorProxy() override = default;

    litebus::Future<::messages::StartInstanceResponse> StartInstance(
        const std::shared_ptr<messages::StartInstanceRequest> &request, const std::vector<int> &cardIDs) override;

    litebus::Future<Status> StopInstance(const std::shared_ptr<messages::StopInstanceRequest> &request,
        bool oomKilled = false) override;

    litebus::Future<messages::SnapshotRuntimeResponse> SnapshotRuntime(
        const std::shared_ptr<messages::SnapshotRuntimeRequest> &request) override;

    litebus::Future<std::map<std::string, messages::RuntimeInstanceInfo>> GetRuntimeInstanceInfos() override;

    void UpdatePrestartRuntimePromise(pid_t pid) override {};

    void ClearCapability() override
    {
    }

    litebus::Future<bool> GracefulShutdown() override
    {
        return litebus::Async(executor_->GetAID(), &ConchExecutor::StopAllSandboxes);
    }
};

}  // namespace functionsystem::runtime_manager
#endif  // RUNTIME_MANAGER_EXECUTOR_CONCH_EXECUTOR_H
