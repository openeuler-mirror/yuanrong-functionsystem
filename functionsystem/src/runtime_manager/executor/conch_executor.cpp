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

#include "conch_executor.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

#include "async/asyncafter.hpp"
#include "common/constants/constants.h"
#include "common/logs/logging.h"
#include "common/metadata/metadata_type.h"
#include "common/resource_view/resource_type.h"
#include "common/utils/collect_status.h"
#include "common/utils/exec_utils.h"
#include "common/utils/files.h"
#include "common/utils/generate_message.h"
#include "common/utils/time_utils.h"
#include "httpd/http.hpp"
#include "httpd/http_connect.hpp"
#include "nlohmann/json.hpp"
#include "runtime_manager/executor/sandboxd/sandbox_command_utils.h"
#include "runtime_manager/utils/utils.h"
#include "utils/os_utils.hpp"

namespace functionsystem::runtime_manager {
// conchd control-plane API serves /api/v1/sandboxes over its Unix socket per the
// Conch "Sandbox HTTP API" reference. Socket path comes from --conch_socket_path.
const std::string CONCH_SANDBOX_PREFIX = "/api/v1/sandboxes";
constexpr size_t HTTP_HEADER_SEPARATOR_LEN = 4;   // length of "\r\n\r\n"
constexpr size_t CONTENT_LENGTH_PREFIX_LEN = 15;  // length of "content-length:"
// HTTP status code boundaries: 0 means "not parsed", 2xx range is success.
constexpr int HTTP_STATUS_UNPARSED = 0;
constexpr int HTTP_STATUS_OK_MIN = 200;
constexpr int HTTP_STATUS_OK_MAX = 300;  // exclusive upper bound of 2xx
constexpr int HTTP_STATUS_NOT_FOUND = 404;
constexpr double CPU_MILLICORES_PER_CORE = 1000.0;  // CPU resource is in milli-cores (1000 = 1 core)
constexpr double DEFAULT_CPU_MILLICORES = 1000.0;   // defaults match the frontend resourceDefaults()
constexpr double DEFAULT_MEMORY_MB = 2048.0;
// conch-init Agent API: Connect RPC served inside the guest on :4064, authenticated by the
// conch-init-token returned in the create response.
constexpr int CONCH_INIT_AGENT_PORT = 4064;
constexpr size_t CONCH_INIT_PAYLOAD_LIMIT_BYTES = 12000;  // guest init-message budget is 16 KiB
// The executor runs on a single-threaded litebus actor: a hung conchd must never block it
// indefinitely. Same 10s budget as the StartProcess curl delivery below.
constexpr int CONCH_UDS_IO_TIMEOUT_S = 10;
// conchd responses are small JSON documents (create response incl. token is ~1 KiB); anything
// beyond this is a protocol violation, not a response we want to buffer.
constexpr size_t CONCH_UDS_MAX_RESPONSE_BYTES = 1024 * 1024;

ConchExecutor::ConchExecutor(const std::string &name, const litebus::AID &functionAgentAID)
    : Executor(name), functionAgentAID_(functionAgentAID)
{
}

void ConchExecutor::Init()
{
    pkgType_ = GetInstallationType();
    YRLOG_INFO("Start init ConchExecutor (conchd direct mode, socket: {})", config_.conchSocketPath);
}

void ConchExecutor::Finalize()
{
    YRLOG_INFO("Start finalize ConchExecutor");
    runtime2portMappings_.clear();
    runtime2sandboxIP_.clear();
    runtime2conchToken_.clear();
    Executor::Finalize();
}

void ConchExecutor::InitConfig()
{
    cmdBuilder_.SetRuntimeConfig(config_);
}

namespace {
// Parse the HTTP status code from the response's first line ("HTTP/1.1 404 Not Found").
// Returns HTTP_STATUS_UNPARSED when the line does not carry a readable code.
int ParseHttpStatusLine(const std::string &response, size_t headerEnd)
{
    int httpStatus = HTTP_STATUS_UNPARSED;
    size_t firstLineEnd = response.find("\r\n");
    if (firstLineEnd == std::string::npos || firstLineEnd >= headerEnd) {
        return httpStatus;
    }
    std::string statusLine = response.substr(0, firstLineEnd);
    size_t sp1 = statusLine.find(' ');
    if (sp1 == std::string::npos) {
        return httpStatus;
    }
    size_t sp2 = statusLine.find(' ', sp1 + 1);
    std::string codeStr = statusLine.substr(sp1 + 1,
        sp2 == std::string::npos ? std::string::npos : sp2 - sp1 - 1);
    try {
        httpStatus = std::stoi(codeStr);
    } catch (std::exception const &e) {
        YRLOG_WARN("failed to parse HTTP status code from '{}': {}", statusLine, e.what());
    }
    return httpStatus;
}

// Build the synthesized non-2xx result: conchd's error body when it parses as an object,
// otherwise a bare {"__http_status": ...} marker. Callers apply operation-specific
// semantics on top (DELETE 404 is idempotent success; create 4xx/429 surfaces conchd's
// own message).
nlohmann::json BuildNon2xxFailure(const std::string &respBody, int httpStatus)
{
    nlohmann::json failure = nlohmann::json::object();
    if (!respBody.empty()) {
        try {
            auto parsed = nlohmann::json::parse(respBody);
            if (parsed.is_object()) {
                failure = parsed;
            }
        } catch (std::exception const &e) {
            YRLOG_WARN("failed to parse conchd error body: {}", e.what());
        }
    }
    failure["__http_status"] = httpStatus;
    return failure;
}

// Parse the Content-Length header value out of an HTTP header block. 0 with
// hasContentLength = false when the header is absent or unparsable.
size_t ParseContentLengthHeader(const std::string &headers, bool &hasContentLength)
{
    std::string lowerHeaders = headers;
    std::transform(lowerHeaders.begin(), lowerHeaders.end(), lowerHeaders.begin(),
        [](unsigned char ch) { return static_cast<unsigned char>(std::tolower(ch)); });
    size_t contentLengthPos = lowerHeaders.find("content-length:");
    if (contentLengthPos == std::string::npos) {
        return 0;
    }
    size_t crlfPos = headers.find("\r\n", contentLengthPos);
    size_t valueStart = contentLengthPos + CONTENT_LENGTH_PREFIX_LEN;
    size_t valueLen = (crlfPos == std::string::npos)
                          ? (headers.length() > valueStart ? headers.length() - valueStart : 0)
                          : crlfPos - valueStart;
    hasContentLength = true;
    size_t contentLength = 0;
    try {
        contentLength = std::stoul(headers.substr(valueStart, valueLen));
    } catch (std::exception const &e) {
        YRLOG_WARN("failed to parse content-length: {}", e.what());
    }
    return contentLength;
}

struct VmResources {
    int vcpuNum;
    int vcpuMax;
    int ramMb;
};

// vcpu_num follows the requested scalar.value (guaranteed vCPUs); vcpu_max follows
// scalar.limit (burst ceiling). Do NOT use GetEffectiveScalarLimit for vcpu_num:
// it prefers scalar.limit over scalar.value, which would pin the guaranteed vCPU
// count to the burst ceiling whenever a limit is set. Memory has no num/max split in
// conchd (single ram_mb), so limit-takes-precedence (GetEffectiveScalarLimit) is the
// right resolution there.
VmResources ResolveVmResources(const messages::RuntimeInstanceInfo &info)
{
    const auto &res = info.runtimeconfig().resources().resources();
    double cpuMillicores = DEFAULT_CPU_MILLICORES;
    double cpuLimit = 0;
    if (auto cpuIt = res.find(CPU_RESOURCE_NAME); cpuIt != res.end() &&
        cpuIt->second.type() == ValueType::Value_Type_SCALAR) {
        const auto &cpuScalar = cpuIt->second.scalar();
        if (cpuScalar.value() > 0) {
            cpuMillicores = cpuScalar.value();
        }
        if (cpuScalar.limit() > 0) {
            cpuLimit = cpuScalar.limit();
        }
    }
    double memMB = DEFAULT_MEMORY_MB;
    if (auto memIt = res.find(MEMORY_RESOURCE_NAME); memIt != res.end()) {
        memMB = Executor::GetEffectiveScalarLimit(memIt->second, DEFAULT_MEMORY_MB);
    }
    int vcpuNum = std::max(1, static_cast<int>(std::ceil(cpuMillicores / CPU_MILLICORES_PER_CORE)));
    int vcpuMax = std::max(1, static_cast<int>(std::ceil(cpuLimit / CPU_MILLICORES_PER_CORE)));
    if (vcpuMax < vcpuNum) {
        vcpuMax = vcpuNum;
    }
    return VmResources{vcpuNum, vcpuMax, static_cast<int>(memMB)};
}

constexpr int CURL_EXIT_OK = 0;
// curl(1) exit code 28: "Operation timeout. The specified time-out period was reached
// before the transfer completed." For a background StartProcess the connect stream
// intentionally stays open, so 28 means the request was accepted and is streaming.
constexpr int CURL_EXIT_OPERATION_TIMEDOUT = 28;

// conch-init StartProcess request body: cmd/args form (the "background" process stays
// attached to its stream), a stable tag derived from the runtimeID for later polls, and
// the runtime environment.
std::string BuildStartProcessRequestBody(const std::string &runtimeID,
    const std::vector<std::string> &command, const std::map<std::string, std::string> &envs)
{
    nlohmann::json body = nlohmann::json::object();
    body["cmd"] = command.front();
    if (command.size() > 1) {
        body["args"] = std::vector<std::string>(command.begin() + 1, command.end());
    }
    body["background"] = true;
    body["tag"] = "yr-rt-" + runtimeID;
    nlohmann::json envJson = nlohmann::json::object();
    for (const auto &kv : envs) {
        envJson[kv.first] = kv.second;
    }
    body["env"] = std::move(envJson);
    return body.dump();
}

// Connect streaming request framing: 1-byte flags (0x00) + 4-byte big-endian length +
// message bytes, delivered over h2c (--http2-prior-knowledge).
std::string BuildConnectEnvelope(const std::string &jsonBody)
{
    std::string payload(1, '\0');
    for (int bytePos = 3; bytePos >= 0; --bytePos) {
        payload.push_back(
            static_cast<char>(static_cast<uint8_t>(jsonBody.size() >> (bytePos * CHAR_BIT))));
    }
    return payload + jsonBody;
}

bool WriteAll(int fd, const char *data, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = ::write(fd, data + off, len - off);
        if (n <= 0) {
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

// Create the three delivery temp files with mkstemp (O_EXCL, 0600, unpredictable names):
// the connect-framed request body, the token header file and the curl stderr capture.
// On failure every already-created file is removed and false is returned.
bool PrepareDeliveryFiles(const std::string &payload, const std::string &authHeader,
    std::string &tmpBody, std::string &tmpHdr, std::string &tmpErr)
{
    char bodyPath[] = "/tmp/conch-start-body-XXXXXX";
    char hdrPath[] = "/tmp/conch-start-hdr-XXXXXX";
    char errPath[] = "/tmp/conch-start-err-XXXXXX";
    int fd = mkstemp(bodyPath);
    if (fd < 0 || !WriteAll(fd, payload.data(), payload.size())) {
        if (fd >= 0) {
            (void)close(fd);
            (void)unlink(bodyPath);
        }
        return false;
    }
    (void)close(fd);
    fd = mkstemp(hdrPath);
    if (fd < 0 || !WriteAll(fd, authHeader.data(), authHeader.size())) {
        if (fd >= 0) {
            (void)close(fd);
            (void)unlink(hdrPath);
        }
        (void)unlink(bodyPath);
        return false;
    }
    (void)close(fd);
    fd = mkstemp(errPath);
    if (fd < 0) {
        (void)unlink(bodyPath);
        (void)unlink(hdrPath);
        return false;
    }
    (void)close(fd);
    tmpBody = bodyPath;
    tmpHdr = hdrPath;
    tmpErr = errPath;
    return true;
}

void CleanupDeliveryFiles(const std::string &tmpBody, const std::string &tmpHdr = "",
    const std::string &tmpErr = "")
{
    (void)unlink(tmpBody.c_str());
    (void)unlink(tmpHdr.c_str());
    (void)unlink(tmpErr.c_str());
}

// Extract a human-readable root cause from a conchd error body: the "error" message plus
// the machine "code" when present.
std::string DescribeConchdError(const nlohmann::json &resp)
{
    std::string detail;
    if (resp.contains("error") && resp["error"].is_string()) {
        detail = resp.value("error", "");
    }
    if (resp.contains("code") && resp["code"].is_string()) {
        detail += (detail.empty() ? "" : " ") + resp.value("code", "");
    }
    return detail;
}

// Deliver the StartProcess request with curl (argv form, no shell, stderr captured to
// tmpErr). Returns the decoded exit code, or -1 when the child could not be spawned or
// waited for.
int RunCurlDelivery(const std::vector<std::string> &argv, const std::string &tmpErr)
{
    std::shared_ptr<litebus::Exec> curl = litebus::Exec::CreateExec("curl", argv, litebus::None(),
        litebus::ExecIO::CreateFileIO("/dev/null"), litebus::ExecIO::CreateFileIO(tmpErr),
        litebus::ExecIO::CreateFileIO(tmpErr));
    if (curl == nullptr) {
        return -1;
    }
    // litebus reaps children through its SIGCHLD handler and reports the RAW waitpid
    // status (e.g. 7168 == WEXITSTATUS 28): decode it before comparing to curl exit codes.
    litebus::Option<int> exitStatus = curl->GetStatus().Get();
    if (!exitStatus.IsSome()) {
        return -1;
    }
    int st = exitStatus.Get();
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

// curl argv for the conch-init Agent API delivery. --fail-with-body makes HTTP-level
// rejections (401/404/5xx ...) exit 22 instead of 0 so they cannot be mistaken for a
// successful delivery; business errors inside the 200 Connect stream remain covered by
// the runtime readiness semantics (PoC limitation).
std::vector<std::string> BuildCurlArgv(const std::string &tmpHdr, const std::string &tmpBody,
    const std::string &domain)
{
    return {
        "--http2-prior-knowledge",
        "-sS",
        "-m",
        "10",
        "--fail-with-body",
        "-o",
        "/dev/null",
        "-H",
        "Content-Type: application/connect+json",
        "-H",
        "Connect-Protocol-Version: 1",
        "-H",
        "@" + tmpHdr,
        "--data-binary",
        "@" + tmpBody,
        "http://" + domain + ":" + std::to_string(CONCH_INIT_AGENT_PORT) +
            "/pb.ProcessService/StartProcess",
    };
}

// conch-init StartProcess expects cmd to be an executable path. The sandbox service
// slot's bootstrap entrypoint is a full shell pipeline ("set -e; export ...; exec ..."),
// so wrap it as sh -c "<joined>" when the first token is not a binary (i.e. it's a
// shell builtin/keyword like "set", "export", "exec").
std::vector<std::string> WrapShellPipelineIfNeeded(std::vector<std::string> command,
    const std::string &runtimeID)
{
    if (command.empty() || command.front() == "/bin/sh" || command.front() == "sh" ||
        command.front() == "/bin/bash" || command.front() == "bash") {
        return command;
    }
    bool firstIsPath = !command.front().empty() && command.front()[0] == '/';
    bool firstIsCommand = command.front() == "python3" || command.front() == "python" ||
                          command.front().find('/') != std::string::npos;
    if (firstIsPath || firstIsCommand) {
        return command;
    }
    std::string joined;
    for (size_t i = 0; i < command.size(); ++i) {
        if (i > 0) {
            joined += " ";
        }
        joined += command[i];
    }
    YRLOG_DEBUG("{}|wrapped bootstrap entrypoint as sh -c ({} tokens)", runtimeID, command.size());
    return {"/bin/sh", "-c", joined};
}
}  // namespace

// Parse conchd's raw HTTP response. 2xx resolves with the parsed JSON (empty body resolves with
// an empty object — e.g. the 204 of DELETE). Non-2xx resolves (instead of failing) with a
// synthesized object carrying "__http_status" plus conchd's {"status","code","error"} body, so
// callers apply operation-specific semantics (DELETE 404 is idempotent success; create 4xx/429
// surfaces conchd's own message). Transport-level garbage still fails the promise.
void ConchExecutor::ParseResponse(litebus::Promise<nlohmann::json> promise, std::string response)
{
    size_t headerEnd = response.find("\r\n\r\n");
    if (headerEnd == std::string::npos) {
        YRLOG_ERROR("invalid HTTP response (no header/body separator)");
        promise.SetFailed(static_cast<int32_t>(ERR_INNER_COMMUNICATION));
        return;
    }
    std::string respBody = response.substr(headerEnd + HTTP_HEADER_SEPARATOR_LEN);
    int httpStatus = ParseHttpStatusLine(response, headerEnd);
    if (httpStatus != HTTP_STATUS_UNPARSED &&
        (httpStatus < HTTP_STATUS_OK_MIN || httpStatus >= HTTP_STATUS_OK_MAX)) {
        YRLOG_WARN("conchd returned non-2xx status: {}, body: {}", httpStatus, respBody);
        promise.SetValue(BuildNon2xxFailure(respBody, httpStatus));
        return;
    }

    YRLOG_INFO("conchd UDS request success, status: {}, body: {}", httpStatus, respBody);
    if (respBody.empty()) {
        promise.SetValue(nlohmann::json::object());
        return;
    }
    try {
        promise.SetValue(nlohmann::json::parse(respBody));
    } catch (std::exception const &e) {
        YRLOG_ERROR("failed to parse conchd response body: {}", e.what());
        promise.SetFailed(static_cast<int32_t>(ERR_INNER_COMMUNICATION));
    }
}

litebus::Future<nlohmann::json> ConchExecutor::SendRequestToConch(const std::string &method,
    const std::string &path, const nlohmann::json &body)
{
    litebus::Promise<nlohmann::json> promise;
    litebus::Future<nlohmann::json> result = promise.GetFuture();
    const std::string socketPath =
        config_.conchSocketPath.empty() ? "/var/run/conch/conchd.sock" : config_.conchSocketPath;
    int fd = ConnectUdsSocket(socketPath);
    if (fd < 0) {
        YRLOG_ERROR("failed to connect to conchd UDS socket: {}", socketPath);
        promise.SetFailed(static_cast<int32_t>(ERR_INNER_COMMUNICATION));
        return result;
    }
    std::string httpRequest = BuildUdsHttpRequest(method, path, body.dump());
    if (!SendUdsRequest(fd, httpRequest)) {
        (void)close(fd);
        promise.SetFailed(static_cast<int32_t>(ERR_INNER_COMMUNICATION));
        return result;
    }
    std::string response;
    if (!ReceiveUdsResponse(fd, response)) {
        (void)close(fd);
        promise.SetFailed(static_cast<int32_t>(ERR_INNER_COMMUNICATION));
        return result;
    }
    (void)close(fd);
    ParseResponse(promise, response);
    return result;
}

bool ConchExecutor::SendUdsRequest(int fd, const std::string &httpRequest)
{
    ssize_t sent = send(fd, httpRequest.c_str(), httpRequest.length(), 0);
    if (sent < 0 || static_cast<size_t>(sent) != httpRequest.length()) {
        YRLOG_ERROR("failed to send request to UDS socket: {}", std::strerror(errno));
        return false;
    }
    return true;
}

bool ConchExecutor::ReceiveUdsResponse(int fd, std::string &response)
{
    char buf[4096];
    size_t headerEnd = std::string::npos;
    size_t contentLength = 0;
    bool hasContentLength = false;
    ssize_t received;
    while ((received = recv(fd, buf, sizeof(buf) - 1, 0)) > 0) {
        buf[received] = '\0';
        response += buf;
        if (response.size() > CONCH_UDS_MAX_RESPONSE_BYTES) {
            YRLOG_ERROR("conchd response exceeds {} bytes, aborting", CONCH_UDS_MAX_RESPONSE_BYTES);
            return false;
        }
        if (headerEnd == std::string::npos) {
            headerEnd = response.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                contentLength = ParseContentLengthHeader(response.substr(0, headerEnd), hasContentLength);
            }
        }
        if (hasContentLength && response.length() - (headerEnd + HTTP_HEADER_SEPARATOR_LEN) >= contentLength) {
            break;
        }
    }
    if (received < 0) {
        YRLOG_ERROR("failed to receive response from UDS socket: {}", std::strerror(errno));
        return false;
    }
    return true;
}

int ConchExecutor::ConnectUdsSocket(const std::string &socketPath)
{
    int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        YRLOG_ERROR("failed to create UDS socket: {}", std::strerror(errno));
        return -1;
    }
    struct sockaddr_un addr;
    (void)memset_s(&addr, sizeof(addr), 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (socketPath.length() >= sizeof(addr.sun_path)) {
        YRLOG_ERROR("socket path too long: {}", socketPath);
        (void)close(fd);
        return -1;
    }
    (void)strncpy_s(addr.sun_path, sizeof(addr.sun_path), socketPath.c_str(), socketPath.length());
    if (::connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        YRLOG_ERROR("failed to connect to UDS {}: {}", socketPath, std::strerror(errno));
        (void)close(fd);
        return -1;
    }
    // Send/receive ceilings so a hung conchd cannot block the single-threaded executor
    // actor forever (recv/send then fail with EAGAIN/EWOULDBLOCK instead of stalling).
    struct timeval ioTimeout;
    ioTimeout.tv_sec = CONCH_UDS_IO_TIMEOUT_S;
    ioTimeout.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &ioTimeout, sizeof(ioTimeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &ioTimeout, sizeof(ioTimeout));
    YRLOG_DEBUG("connected to UDS socket: {}", socketPath);
    return fd;
}

std::string ConchExecutor::BuildUdsHttpRequest(const std::string &method, const std::string &path,
    const std::string &body)
{
    std::ostringstream oss;
    oss << method << " " << path << " HTTP/1.1\r\n";
    oss << "Host: localhost\r\n";
    oss << "Content-Type: application/json\r\n";
    oss << "Content-Length: " << body.length() << "\r\n";
    oss << "Connection: close\r\n";
    oss << "\r\n";
    oss << body;
    return oss.str();
}

bool ConchExecutor::IsReadonlyMount(const nlohmann::json &mount)
{
    const auto it = mount.find("readonly");
    if (it == mount.end() || (!it->is_boolean() && !it->is_string())) {
        return false;
    }
    if (it->is_boolean()) {
        return it->get<bool>();
    }
    const auto &s = it->get_ref<const std::string &>();
    return s == "true" || s == "1";
}

void ConchExecutor::BindHostLogDir(const std::string &runtimeID, nlohmann::json &volumeMounts)
{
    const std::string hostLogDir = litebus::os::Join(config_.runtimeLogPath, config_.runtimeStdLogDir);
    if (!hostLogDir.empty() && IsSafeBindSource(hostLogDir) && litebus::os::ExistPath(hostLogDir)) {
        volumeMounts.push_back({
            {"source", hostLogDir},
            {"path", hostLogDir},
            {"readonly", false},
        });
        return;
    }
    YRLOG_WARN("{}|skip log dir volume mount (path={}, safe={}, exists={}); yr logs may stay in-guest",
        runtimeID, hostLogDir, IsSafeBindSource(hostLogDir), litebus::os::ExistPath(hostLogDir));
}

nlohmann::json ConchExecutor::ParseBindMounts(const std::string &rootfsJson, const std::string &runtimeID)
{
    nlohmann::json volumeMounts = nlohmann::json::array();
    BindHostLogDir(runtimeID, volumeMounts);
    if (rootfsJson.empty()) {
        return volumeMounts;
    }
    try {
        const auto rootfs = nlohmann::json::parse(rootfsJson);
        if (rootfs.contains("mounts") && rootfs["mounts"].is_array()) {
            for (const auto &m : rootfs["mounts"]) {
                if (!m.is_object() || !m.contains("source") || !m.contains("target")) {
                    continue;
                }
                const std::string source = m["source"].get<std::string>();
                const std::string target = m["target"].get<std::string>();
                // Same safety gate as the bootstrap root and the host log dir (and
                // docker_executor's bind mounts): unsafe sources are skipped with a WARN
                // instead of failing the create.
                if (source.empty() || target.empty() || !IsSafeBindSource(source)) {
                    YRLOG_WARN("{}|skipping unsafe or invalid rootfs mount {} -> {}", runtimeID, source, target);
                    continue;
                }
                volumeMounts.push_back({
                    {"source", source},
                    {"path", target},
                    {"readonly", IsReadonlyMount(m)},
                });
            }
        }
    } catch (const std::exception &e) {
        YRLOG_WARN("{}|failed to parse rootfs mounts: {}, skip mounts", runtimeID, e.what());
    }
    return volumeMounts;
}

nlohmann::json ConchExecutor::BuildCreateBody(const std::shared_ptr<messages::StartInstanceRequest> &request,
    const std::shared_ptr<runtime::v1::StartRequest> &start)
{
    const auto &info = request->runtimeinstanceinfo();
    const auto &runtimeID = info.runtimeid();
    const auto &deployOpts = info.deploymentconfig().deployoptions();
    auto getOpt = [&](const std::string &key) {
        auto it = deployOpts.find(key);
        return it != deployOpts.end() ? it->second : std::string{};
    };
    const std::string rootfsJson = getOpt(CONTAINER_ROOTFS);
    // Tolerant on purpose: an empty/missing template name is a valid configuration
    // here (conchd falls back to sandbox.default_spec), so parse errors just leave
    // it empty instead of failing the create.
    std::string templateName;
    (void)ParseRootfsImageUrl(rootfsJson, templateName);

    // resources: millicores → vCPU (ceil), memory stays in MiB
    const VmResources vm = ResolveVmResources(info);

    // guest init env: keep small (sandbox_id + token + network + env share 16 KiB)
    nlohmann::json env = nlohmann::json::object();
    for (const auto &kv : start->envs()) {
        env[kv.first] = kv.second;
    }
    std::string envDump = env.dump();
    if (envDump.size() > CONCH_INIT_PAYLOAD_LIMIT_BYTES) {
        YRLOG_WARN("{}|guest env payload {} bytes exceeds the ~16KiB init budget, sending empty env",
            runtimeID, envDump.size());
        env = nlohmann::json::object();
    }

    // volumeMounts: bootstrap root → /__yuanrong, host log dir, rootfs mounts
    nlohmann::json volumeMounts = nlohmann::json::array();
    const auto &bc = info.bootstrapconfig();
    if (!bc.root().empty() && IsSafeBindSource(bc.root()) && litebus::os::ExistPath(bc.root())) {
        volumeMounts.push_back({
            {"source", bc.root()},
            {"path", "/__yuanrong"},
            {"readonly", false},
        });
    } else if (!bc.root().empty()) {
        YRLOG_WARN("{}|bootstrap root {} is unsafe or missing, skipping bootstrap mount", runtimeID, bc.root());
    }
    nlohmann::json fsMounts = ParseBindMounts(rootfsJson, runtimeID);
    for (auto &m : fsMounts) {
        volumeMounts.push_back(std::move(m));
    }

    nlohmann::json body = nlohmann::json::object();
    if (!templateName.empty()) {
        body["template_name"] = templateName;
    }
    body["vcpu_num"] = vm.vcpuNum;
    body["vcpu_max"] = vm.vcpuMax;
    body["ram_mb"] = vm.ramMb;
    body["env"] = std::move(env);
    if (!volumeMounts.empty()) {
        body["volumeMounts"] = std::move(volumeMounts);
    }
    // Permissive outbound so the in-guest runtime can reach its function_proxy. The
    // lifecycle create is the only network-policy touch point in this iteration (network
    // update is out of scope).
    body["network"] = {{"allow_internet_access", true}};

    YRLOG_INFO("{}|conchd create body: {}", runtimeID, body.dump());
    return body;
}

litebus::Future<runtime::v1::StartResponse> ConchExecutor::CreateSandbox(
    const std::shared_ptr<messages::StartInstanceRequest> &request,
    const std::shared_ptr<runtime::v1::StartRequest> &start)
{
    const auto &runtimeID = request->runtimeinstanceinfo().runtimeid();
    litebus::Promise<runtime::v1::StartResponse> promise;
    nlohmann::json createRequest = BuildCreateBody(request, start);

    SendRequestToConch("POST", CONCH_SANDBOX_PREFIX, createRequest)
        .OnComplete([this, runtimeID, promise](const litebus::Future<nlohmann::json> &future) mutable {
            auto failWith = [&](const std::string &message) {
                runtime::v1::StartResponse failRsp{};
                failRsp.set_code(static_cast<int32_t>(StatusCode::ERR_INNER_COMMUNICATION));
                failRsp.set_message(message);
                promise.SetValue(failRsp);
            };
            if (future.IsError()) {
                YRLOG_ERROR("{}|failed to create sandbox (transport): {}", runtimeID, future.GetErrorCode());
                failWith("Failed to create conch sandbox");
                return;
            }
            const nlohmann::json &createResp = future.Get();

            // conchd error model: {"status":"error","code":...,"error":...} with a
            // non-2xx "__http_status" injected by ParseResponse.
            if (createResp.contains("__http_status")) {
                int httpStatus = createResp.value("__http_status", 0);
                std::string detail = DescribeConchdError(createResp);
                YRLOG_ERROR("{}|conchd create failed with HTTP {}: {}", runtimeID, httpStatus, detail);
                failWith("Failed to create conch sandbox: " + detail);
                return;
            }

            if (!createResp.contains("sandboxID") || !createResp["sandboxID"].is_string()) {
                YRLOG_ERROR("{}|conchd create response does not contain sandboxID", runtimeID);
                failWith("Create conch sandbox response does not contain sandboxID");
                return;
            }
            std::string sandboxID = createResp.value("sandboxID", "");
            YRLOG_INFO("{}|conch sandbox created: {}", runtimeID, sandboxID);
            runtime2sandboxID_[runtimeID] = sandboxID;

            // domain is the guest VM IP: records downstream as the instance address and
            // forms the conch-init Agent API target for StartProcess.
            if (createResp.contains("domain") && createResp["domain"].is_string()) {
                runtime2sandboxIP_[runtimeID] = createResp.value("domain", "");
            }
            if (createResp.contains("conchInitAccessToken") && createResp["conchInitAccessToken"].is_string()) {
                runtime2conchToken_[runtimeID] = createResp.value("conchInitAccessToken", "");
            }

            runtime::v1::StartResponse rsp{};
            rsp.set_code(0);
            rsp.set_message("success");
            rsp.set_id(sandboxID);
            promise.SetValue(rsp);
        });
    return promise.GetFuture();
}

Status ConchExecutor::StartRrtProcess(const std::string &runtimeID, const std::string &domain,
    const std::string &token, const std::vector<std::string> &command,
    const std::map<std::string, std::string> &envs)
{
    if (command.empty()) {
        return Status(StatusCode::RUNTIME_MANAGER_CREATE_EXEC_FAILED, "empty runtime command");
    }
    if (domain.empty()) {
        return Status(StatusCode::ERR_INNER_COMMUNICATION, "conch sandbox domain is empty");
    }
    if (token.empty()) {
        return Status(StatusCode::ERR_INNER_COMMUNICATION, "conch init token is empty");
    }

    std::string jsonBody = BuildStartProcessRequestBody(runtimeID, command, envs);

    // Connect streaming request framing: 1-byte flags (0x00) + 4-byte big-endian length +
    // message bytes, delivered over h2c (--http2-prior-knowledge).
    const std::string payload = BuildConnectEnvelope(jsonBody);

    // Unpredictable O_EXCL temp files (mkstemp, 0600): predictable /tmp names would let a
    // local attacker pre-create/symlink the body or stderr path. The token moves to a
    // 0600 header file consumed by curl's "-H @file" so it never appears in curl's argv
    // (/proc/<pid>/cmdline is world-readable) — same secret, invisible to other users.
    std::string tmpBody;
    std::string tmpHdr;
    std::string tmpErr;
    if (!PrepareDeliveryFiles(payload, "conch-init-token: " + token + "\r\n", tmpBody, tmpHdr, tmpErr)) {
        return Status(StatusCode::ERR_INNER_COMMUNICATION, "failed to write StartProcess files");
    }

    YRLOG_INFO("{}|start RRT via conch-init Agent API: {}", runtimeID, jsonBody);
    // Blocking wait (PoC): curl is capped by -m 10 so the actor blocks at most that long.
    int rc = RunCurlDelivery(BuildCurlArgv(tmpHdr, tmpBody, domain), tmpErr);
    CleanupDeliveryFiles(tmpBody, tmpHdr);
    if (rc < 0) {
        CleanupDeliveryFiles(tmpErr);
        return Status(StatusCode::ERR_INNER_COMMUNICATION, "failed to spawn or wait for curl StartProcess");
    }
    // rc == CURL_EXIT_OK: complete response received.
    // rc == CURL_EXIT_OPERATION_TIMEDOUT: background StartProcess streams stay open; the
    // "start" event (with PID) was already delivered. The process is running.
    if (rc == CURL_EXIT_OK || rc == CURL_EXIT_OPERATION_TIMEDOUT) {
        YRLOG_INFO("{}|RRT StartProcess delivered to {} (curl rc={}, {})", runtimeID, domain, rc,
            rc == CURL_EXIT_OPERATION_TIMEDOUT ? "stream timeout, process started" : "complete");
        CleanupDeliveryFiles(tmpErr);
        return Status::OK();
    }
    std::ifstream errIn(tmpErr, std::ios::in);
    std::string errTail((std::istreambuf_iterator<char>(errIn)), std::istreambuf_iterator<char>());
    CleanupDeliveryFiles(tmpErr);
    YRLOG_ERROR("{}|StartProcess delivery failed rc({}): {}", runtimeID, rc, errTail);
    return Status(StatusCode::ERR_INNER_COMMUNICATION,
        "Failed to deliver StartProcess to conch-init rc=" + std::to_string(rc) + ": " + errTail);
}

litebus::Future<messages::StartInstanceResponse> ConchExecutor::StartInstance(
    const std::shared_ptr<messages::StartInstanceRequest> &request, const std::vector<int> &cardIDs)
{
    const auto &info = request->runtimeinstanceinfo();

    auto runtimeID = info.runtimeid();
    auto instanceID = info.instanceid();

    std::string language = info.runtimeconfig().language();
    std::string port;
    auto tlsConfig = info.runtimeconfig().tlsconfig();
    RuntimeFeatures features;
    if (tlsConfig.enableservermode()) {
        port = tlsConfig.posixport();
        features.serverMode = false;
    }
    std::vector<std::string> args;
    if (auto status = cmdBuilder_.GetBuildArgs(language, port, request, args); status.IsError()) {
        YRLOG_ERROR("{}|{}|get build args failed, can not start instanceID({}), runtimeID({})", info.traceid(),
            info.requestid(), info.instanceid(), runtimeID);
        auto response = GenFailStartInstanceResponse(request, status.StatusCode(), status.GetMessage());
        response.mutable_startruntimeinstanceresponse()->set_executortype(
            static_cast<int32_t>(EXECUTOR_TYPE::CONCH));
        return response;
    }

    // Conch microVM uses VM-level networking (no published host ports): every user port
    // forward maps 1:1 to the guest's domain IP. Emitted as the docker/supervisor JSON form
    // so the deploy response carries portmappings downstream as the portForward extension.
    const auto &deployOpts = info.deploymentconfig().deployoptions();
    auto networkIter = deployOpts.find(CONTAINER_NETWORK);
    if (networkIter != deployOpts.end() && !networkIter->second.empty()) {
        auto forwardConfigs = ParseForwardPorts(networkIter->second);
        nlohmann::json portJson = nlohmann::json::array();
        for (const auto &fc : forwardConfigs) {
            portJson.push_back(fc.protocol + ":" + std::to_string(fc.containerPort) + ":" +
                               std::to_string(fc.containerPort));
        }
        if (!portJson.empty()) {
            runtime2portMappings_[info.runtimeid()] = portJson.dump();
        }
    }

    YRLOG_INFO("begin to start conch sandbox for runtime({}) instance({})", runtimeID, instanceID);
    auto future = StartRuntime(request, language, GenerateEnvs(config_, request, port, cardIDs, features), args);
    // Producer side of the pending-delete mechanism consumed by OnStartInstanceCompleted
    // and StopInstance (same bookkeeping as docker_executor).
    inProgressStarts_[runtimeID] = future;
    return future;
}

litebus::Future<messages::StartInstanceResponse> ConchExecutor::StartRuntime(
    const std::shared_ptr<messages::StartInstanceRequest> &request, const std::string &language, const Envs &envs,
    const std::vector<std::string> &args)
{
    const auto &info = request->runtimeinstanceinfo();
    const auto &options = info.deploymentconfig().deployoptions();
    std::string execPath;
    auto execPathIter = options.find(EXEC_PATH);
    if (execPathIter != options.end()) {
        execPath = execPathIter->second;
    } else {
        execPath = cmdBuilder_.GetExecPathFromRuntimeConfig(info.runtimeconfig());
    }

    litebus::Promise<messages::StartInstanceResponse> promise;
    StartByRuntimeID(request, {{PARAM_EXEC_PATH, execPath}, {PARAM_LANGUAGE, language}}, args, envs)
        .OnComplete([this, request, promise, info](const litebus::Future<runtime::v1::StartResponse> &future) mutable {
            const auto runtimeID = info.runtimeid();
            if (future.IsError()) {
                YRLOG_ERROR("{}|{}|start runtime failed in conch, error code: {}", info.traceid(),
                    info.requestid(), future.GetErrorCode());
                // Failure terminal state: drain the in-flight bookkeeping so a later
                // StopInstance does not park a pendingDelete that no one will consume
                // (same as docker_executor's failure path).
                (void)inProgressStarts_.erase(runtimeID);
                promise.SetFailed(future.GetErrorCode());
                return;
            }
            const auto &response = future.Get();
            if (response.code() != static_cast<int32_t>(StatusCode::SUCCESS)) {
                YRLOG_ERROR("{}|{}|failed to start runtime in conch, code({}) message({})", info.traceid(),
                    info.requestid(), response.code(), response.message());
                (void)inProgressStarts_.erase(runtimeID);
                auto startResponse =
                    GenFailStartInstanceResponse(request, RUNTIME_MANAGER_CREATE_EXEC_FAILED, response.message());
                startResponse.mutable_startruntimeinstanceresponse()->set_executortype(
                    static_cast<int32_t>(EXECUTOR_TYPE::CONCH));
                promise.SetValue(startResponse);
                return;
            }

            std::string sandboxIP;
            if (auto node = runtime2sandboxIP_.extract(runtimeID); !node.empty()) {
                sandboxIP = std::move(node.mapped());
                runtime2sandboxIP_[runtimeID] = sandboxIP;
            }
            auto startInstanceResponse = GenSuccessStartInstanceResponse(request, response.id(), sandboxIP);
            litebus::Async(GetAID(), &ConchExecutor::OnStartInstanceCompleted, runtimeID, startInstanceResponse)
                .OnComplete([promise](const litebus::Future<messages::StartInstanceResponse> &innerFuture) mutable {
                    if (innerFuture.IsError()) {
                        promise.SetFailed(innerFuture.GetErrorCode());
                        return;
                    }
                    promise.SetValue(innerFuture.Get());
                });
        });
    return promise.GetFuture();
}

static Envs BuildMountForCodes(const std::shared_ptr<runtime::v1::StartRequest> &start,
    const std::shared_ptr<messages::StartInstanceRequest> &request, const Envs &envs)
{
    Envs updateEnv = envs;
    auto workingDirIter = envs.posixEnvs.find(UNZIPPED_WORKING_DIR);
    if (workingDirIter == envs.posixEnvs.end() || workingDirIter->second.empty()) {
        return updateEnv;
    }
    auto deploySpec = request->runtimeinstanceinfo().deploymentconfig();
    auto layerPath = litebus::os::Join(deploySpec.deploydir(), RUNTIME_LAYER_DIR_NAME);
    auto funcPath = litebus::os::Join(layerPath, RUNTIME_FUNC_DIR_NAME);
    auto code = start->add_mounts();
    code->set_type("bind");

    auto libPathIter = envs.posixEnvs.find("YR_FUNCTION_LIB_PATH");
    if (libPathIter != envs.posixEnvs.end() && !libPathIter->second.empty()) {
        funcPath = libPathIter->second;
    }
    code->set_host_path(workingDirIter->second);
    std::string funcPathTarget = funcPath;
    std::replace(funcPathTarget.begin(), funcPathTarget.end(), '/', '-');
    code->set_target(request->runtimeinstanceinfo().container().mountpoint());

    updateEnv.posixEnvs[UNZIPPED_WORKING_DIR] = code->target();
    updateEnv.posixEnvs["YR_FUNCTION_LIB_PATH"] = code->target();
    updateEnv.posixEnvs["FUNCTION_LIB_PATH"] = code->target();

    for (auto &layer : GenerateLayerPath(request->runtimeinstanceinfo())) {
        auto code = start->add_mounts();
        code->set_type("bind");
        code->set_host_path(layer);
        std::string target = layer;
        std::replace(target.begin(), target.end(), '/', '-');
        code->set_target(litebus::os::Join("/opt", target));
    }
    return updateEnv;
}

litebus::Future<runtime::v1::StartResponse> ConchExecutor::StartByRuntimeID(
    const std::shared_ptr<messages::StartInstanceRequest> &request,
    const std::map<std::string, std::string> startRuntimeParams, const std::vector<std::string> &buildArgs,
    const Envs &envs)
{
    const auto &runtimeID = request->runtimeinstanceinfo().runtimeid();
    litebus::Promise<runtime::v1::StartResponse> promise;
    auto start = std::make_shared<runtime::v1::StartRequest>();
    BuildRuntimeCommands(start.get(), buildArgs);
    SetRequestEnvsAndLogsForStart(start.get(), BuildMountForCodes(start, request, envs), request);

    std::vector<std::string> command = ResolveRuntimeCommand(request, startRuntimeParams, buildArgs);
    if (command.empty()) {
        runtime::v1::StartResponse rsp{};
        rsp.set_code(static_cast<int32_t>(StatusCode::RUNTIME_MANAGER_CREATE_EXEC_FAILED));
        rsp.set_message("no runtime command for conch sandbox");
        promise.SetValue(rsp);
        return promise.GetFuture();
    }

    CreateSandbox(request, start)
        .OnComplete([this, runtimeID, command, promise, start](
            const litebus::Future<runtime::v1::StartResponse> &future) mutable {
            OnCreateSandboxForStartCompleted(runtimeID, command, start, promise, future);
        });
    return promise.GetFuture();
}

std::vector<std::string> ConchExecutor::ResolveRuntimeCommand(
    const std::shared_ptr<messages::StartInstanceRequest> &request,
    const std::map<std::string, std::string> &startRuntimeParams, const std::vector<std::string> &buildArgs)
{
    const auto &execPath = startRuntimeParams.at(PARAM_EXEC_PATH);
    auto language = startRuntimeParams.at(PARAM_LANGUAGE);
    const auto &runtimeID = request->runtimeinstanceinfo().runtimeid();

    // In-guest runtime command: prefer the sandbox service slot's bootstrap entrypoint/cmd
    // (same source as the sandboxd backend); fall back to the language build args for the
    // agent-API inline path.
    std::vector<std::string> command = BuildBootstrapCommands(request);
    if (!command.empty()) {
        return WrapShellPipelineIfNeeded(std::move(command), runtimeID);
    }
    command = buildArgs;
    if (!command.empty() && !execPath.empty() && command.front() != execPath) {
        command.insert(command.begin(), execPath);
    }
    if (language.find(PYTHON_LANGUAGE) != std::string::npos && command.empty() && !execPath.empty()) {
        // Resolve yr_runtime_main inside the guest (as the docker backend does): the
        // guest image's yr layout may differ from the host's, so the runtimePath-based
        // path can miss. os.execv keeps the PID.
        std::string yrServerPath =
            "import os,sys;"
            "p=os.path.join(os.path.dirname(__import__('yr').__file__),'main','yr_runtime_main.py');"
            "os.execv(sys.executable,[sys.executable,'-u',p]+sys.argv[1:])";
        command = {execPath, "-u", "-c", yrServerPath};
    }
    return WrapShellPipelineIfNeeded(std::move(command), runtimeID);
}

void ConchExecutor::OnCreateSandboxForStartCompleted(const std::string &runtimeID,
    const std::vector<std::string> &command, const std::shared_ptr<runtime::v1::StartRequest> &start,
    litebus::Promise<runtime::v1::StartResponse> promise,
    const litebus::Future<runtime::v1::StartResponse> &future)
{
    if (future.IsError()) {
        YRLOG_ERROR("{}|create conch sandbox failed, error code: {}", runtimeID, future.GetErrorCode());
        promise.SetFailed(future.GetErrorCode());
        return;
    }
    const auto &createResp = future.Get();
    if (createResp.code() != static_cast<int32_t>(StatusCode::SUCCESS)) {
        YRLOG_ERROR("{}|failed to create conch sandbox, code({}) message({})", runtimeID, createResp.code(),
            createResp.message());
        runtime::v1::StartResponse rsp{};
        rsp.set_code(createResp.code());
        rsp.set_message(createResp.message());
        promise.SetValue(rsp);
        return;
    }
    const std::string &sandboxId = createResp.id();
    std::string domain;
    std::string token;
    if (auto it = runtime2sandboxIP_.find(runtimeID); it != runtime2sandboxIP_.end()) {
        domain = it->second;
    }
    if (auto it = runtime2conchToken_.find(runtimeID); it != runtime2conchToken_.end()) {
        token = it->second;
    }

    std::map<std::string, std::string> envMap(start->envs().begin(), start->envs().end());
    Status status = StartRrtProcess(runtimeID, domain, token, command, envMap);
    if (!status.IsOk()) {
        YRLOG_ERROR("{}|failed to start RRT via conch-init: {}", runtimeID, status.GetMessage());
        // The sandbox exists on conchd side but the in-guest runtime never came up:
        // tear it down (and drop the local mappings) so the failure path does not
        // leak a microVM.
        CleanupSandboxAfterFailure(runtimeID, sandboxId, true);
        runtime::v1::StartResponse rsp{};
        rsp.set_code(static_cast<int32_t>(StatusCode::ERR_INNER_COMMUNICATION));
        rsp.set_message(status.GetMessage());
        promise.SetValue(rsp);
        return;
    }
    runtime::v1::StartResponse rsp{};
    rsp.set_code(0);
    rsp.set_message("success");
    rsp.set_id(sandboxId);
    promise.SetValue(rsp);
}

void ConchExecutor::CleanupRuntimeMappings(const std::string &runtimeID)
{
    runtime2sandboxID_.erase(runtimeID);
    runtime2sandboxIP_.erase(runtimeID);
    runtime2conchToken_.erase(runtimeID);
    runtime2portMappings_.erase(runtimeID);
}

litebus::Future<runtime::v1::DeleteResponse> ConchExecutor::DoDeleteSandbox(
    const std::shared_ptr<runtime::v1::DeleteRequest> &req)
{
    std::string path = CONCH_SANDBOX_PREFIX + "/" + req->id();
    litebus::Promise<runtime::v1::DeleteResponse> promise;
    SendRequestToConch("DELETE", path)
        .OnComplete([promise, req](const litebus::Future<nlohmann::json> &future) mutable {
            if (future.IsError()) {
                promise.SetFailed(future.GetErrorCode());
                return;
            }
            const auto &resp = future.Get();
            // conchd DELETE is NOT idempotent: it returns 404 for a missing target. Treat
            // 404 as an already-deleted success so retry paths converge to OK.
            if (resp.contains("__http_status") && resp.value("__http_status", 0) == HTTP_STATUS_NOT_FOUND) {
                YRLOG_INFO("sandbox {} already deleted (404), treat as success", req->id());
            } else if (resp.contains("__http_status")) {
                std::string detail = resp.contains("error") && resp["error"].is_string() ? resp.value("error", "")
                                                                                         : "conchd delete failed";
                promise.SetFailed(static_cast<int32_t>(ERR_INNER_COMMUNICATION));
                YRLOG_ERROR("failed to delete sandbox {}: {} ({})", req->id(), detail,
                    resp.value("__http_status", 0));
                return;
            }
            promise.SetValue(runtime::v1::DeleteResponse{});
        });
    return promise.GetFuture();
}

litebus::Future<Status> ConchExecutor::StopInstance(const std::shared_ptr<messages::StopInstanceRequest> &request,
    bool oomKilled)
{
    auto runtimeID = request->runtimeid();
    auto sandboxIDIter = runtime2sandboxID_.find(runtimeID);
    if (sandboxIDIter == runtime2sandboxID_.end()) {
        // Mirrors docker_executor: the create may still be in flight (sandboxID not yet
        // written back, or StartRrtProcess still blocking on the conch-init Agent API).
        // Mark the runtime for a deferred delete instead of answering "nothing to do" —
        // OnStartInstanceCompleted drains pendingDeletes_ once the start settles.
        if (inProgressStarts_.find(runtimeID) != inProgressStarts_.end()) {
            YRLOG_INFO("{}|runtime({}) is starting, mark as pending delete", request->requestid(), runtimeID);
            pendingDeletes_.insert(runtimeID);
            return Status::OK();
        }
        YRLOG_ERROR("sandbox ID not found for runtime({})", runtimeID);
        return Status::OK();
    }

    std::string sandboxID = sandboxIDIter->second;
    auto deleteReq = std::make_shared<runtime::v1::DeleteRequest>();
    deleteReq->set_id(sandboxID);
    YRLOG_INFO("{}|delete conch sandbox: {} for runtime: {}", request->requestid(), sandboxID, runtimeID);
    litebus::Promise<Status> promise;
    DoDeleteSandbox(deleteReq)
        .OnComplete([this, runtimeID, promise](const litebus::Future<runtime::v1::DeleteResponse> &future) mutable {
            CleanupRuntimeMappings(runtimeID);
            runtimeInstanceInfoMap_.erase(runtimeID);
            if (future.IsError()) {
                YRLOG_ERROR("failed to delete sandbox for runtime({}), error code: {}", runtimeID,
                    future.GetErrorCode());
                promise.SetValue(Status(static_cast<StatusCode>(future.GetErrorCode()),
                    "Failed to delete sandbox for runtime " + runtimeID));
                return;
            }
            YRLOG_INFO("successfully deleted conch sandbox for runtime({})", runtimeID);
            promise.SetValue(Status::OK());
        });
    return promise.GetFuture();
}

void ConchExecutor::CleanupSandboxAfterFailure(const std::string &runtimeID, const std::string &sandboxId,
    bool cleanMappings)
{
    TerminateSandbox(runtimeID, sandboxId)
        .OnComplete([this, runtimeID, sandboxId, cleanMappings](const litebus::Future<Status> &future) mutable {
            if (future.IsError()) {
                YRLOG_WARN("{}|failed to cleanup sandbox {} after failure", runtimeID, sandboxId);
            }
            if (cleanMappings) {
                CleanupRuntimeMappings(runtimeID);
            }
        });
}

litebus::Future<messages::StartInstanceResponse> ConchExecutor::OnStartInstanceCompleted(
    const std::string &runtimeID, const messages::StartInstanceResponse &response)
{
    (void)inProgressStarts_.erase(runtimeID);
    if (pendingDeletes_.erase(runtimeID) > 0) {
        YRLOG_INFO("runtime({}) finish start, but has pending delete, start cleaning up", runtimeID);
        if (response.code() == static_cast<int32_t>(StatusCode::SUCCESS)) {
            auto stopReq = std::make_shared<messages::StopInstanceRequest>();
            stopReq->set_runtimeid(runtimeID);
            stopReq->set_requestid("cleanup-" + runtimeID);
            litebus::Async(GetAID(), &ConchExecutor::StopInstance, stopReq, false);
        }
    }
    return response;
}

litebus::Future<Status> ConchExecutor::TerminateSandbox(const std::string &runtimeID, const std::string &sandboxID)
{
    YRLOG_INFO("terminate conch sandbox({}) for runtime({})", sandboxID, runtimeID);
    auto deleteReq = std::make_shared<runtime::v1::DeleteRequest>();
    deleteReq->set_id(sandboxID);
    litebus::Promise<Status> promise;
    DoDeleteSandbox(deleteReq).OnComplete([promise, sandboxID, runtimeID](
        const litebus::Future<runtime::v1::DeleteResponse> &future) mutable {
        if (future.IsError()) {
            YRLOG_ERROR("failed to terminate sandbox({}) for runtime({}), error code: {}", sandboxID, runtimeID,
                future.GetErrorCode());
            promise.SetValue(
                Status(static_cast<StatusCode>(future.GetErrorCode()), "Failed to terminate sandbox " + sandboxID));
            return;
        }
        promise.SetValue(Status::OK());
    });
    return promise.GetFuture();
}

messages::StartInstanceResponse ConchExecutor::GenSuccessStartInstanceResponse(
    const std::shared_ptr<messages::StartInstanceRequest> &request, const std::string &sandboxID,
    const std::string &sandboxIP)
{
    messages::StartInstanceResponse response;
    response.set_code(static_cast<int32_t>(StatusCode::SUCCESS));
    response.set_message("start instance success");
    auto info = request->runtimeinstanceinfo();
    const auto &runtimeID = info.runtimeid();

    response.set_requestid(info.requestid());
    response.mutable_startruntimeinstanceresponse()->set_executortype(static_cast<int32_t>(EXECUTOR_TYPE::CONCH));

    auto instanceResponse = response.mutable_startruntimeinstanceresponse();
    instanceResponse->set_runtimeid(runtimeID);
    instanceResponse->set_containerid(sandboxID);
    instanceResponse->set_containerip(sandboxIP);
    YRLOG_DEBUG("{}|{}|instance({}) runtime({}) with container({}), sandboxIP({})", info.traceid(), info.requestid(),
        info.instanceid(), runtimeID, sandboxID, sandboxIP);

    // set to be zero; conch backend pid is fixed null and never consumed here.
    instanceResponse->set_pid(0);
    auto portMappingsIter = runtime2portMappings_.find(runtimeID);
    if (portMappingsIter != runtime2portMappings_.end()) {
        instanceResponse->set_port(portMappingsIter->second);
    }
    return response;
}

litebus::Future<messages::SnapshotRuntimeResponse> ConchExecutor::SnapshotRuntime(
    const std::shared_ptr<messages::SnapshotRuntimeRequest> &request)
{
    messages::SnapshotRuntimeResponse response;
    response.set_requestid(request->requestid());
    response.set_code(static_cast<int32_t>(StatusCode::GRPC_UNIMPLEMENTED));
    response.set_message("Snapshot is not supported for conch-based runtime in this iteration");
    YRLOG_WARN("{}|SnapshotRuntime is not supported for ConExecutor", request->requestid());
    return response;
}

std::map<std::string, messages::RuntimeInstanceInfo> ConchExecutor::GetRuntimeInstanceInfos()
{
    return runtimeInstanceInfoMap_;
}

void ConchExecutor::BuildRuntimeCommands(runtime::v1::StartRequest *request, const std::vector<std::string> &buildArgs)
{
    // Build commands for runtime
    for (const auto &arg : buildArgs) {
        request->add_command(arg);
    }
}

void ConchExecutor::SetRequestEnvsAndLogsForStart(runtime::v1::StartRequest *req, const Envs &envs,
    const std::shared_ptr<messages::StartInstanceRequest> &request)
{
    const auto &runtimeID = request->runtimeinstanceinfo().runtimeid();
    const std::map<std::string, std::string> combineEnvs = cmdBuilder_.CombineEnvs(envs);
    req->mutable_envs()->insert(combineEnvs.begin(), combineEnvs.end());
    (*req->mutable_envs())[YR_ONLY_STDOUT] = "true";

    std::string stdOut;
    std::string stdErr;
    ConfigRuntimeRedirectLog(stdOut, stdErr, runtimeID);  // base Executor impl (shared)
    req->set_stdout(stdOut);
    req->set_stderr(stdErr);
}

litebus::Future<Status> ConchExecutor::NotifyInstancesDiskUsageExceedLimit(const std::string &description,
    const int limit)
{
    YRLOG_INFO("notify instances disk usage exceed limit: {}", description);
    return Status::OK();
}

litebus::Future<messages::UpdateCredResponse> ConchExecutor::UpdateCredForRuntime(
    const std::shared_ptr<messages::UpdateCredRequest> &request)
{
    auto runtimeID = request->runtimeid();
    YRLOG_INFO("update credentials for runtime({})", runtimeID);
    messages::UpdateCredResponse response;
    response.set_requestid(request->requestid());
    response.set_code(0);
    response.set_message("update credentials success");
    return response;
}

bool ConchExecutor::IsRuntimeActive(const std::string &runtimeID)
{
    auto it = runtime2sandboxID_.find(runtimeID);
    return it != runtime2sandboxID_.end();
}

litebus::Future<bool> ConchExecutor::StopAllSandboxes()
{
    std::list<litebus::Future<Status>> futures;
    YRLOG_INFO("{} conch sandboxes need to stop", runtime2sandboxID_.size());
    std::vector<std::string> runtimeIDs;
    runtimeIDs.reserve(runtime2sandboxID_.size());
    for (const auto &kv : runtime2sandboxID_) {
        runtimeIDs.push_back(kv.first);
    }
    for (const auto &runtimeID : runtimeIDs) {
        const auto it = runtime2sandboxID_.find(runtimeID);
        if (it == runtime2sandboxID_.end()) {
            continue;
        }
        futures.emplace_back(TerminateSandbox(runtimeID, it->second));
        YRLOG_INFO("stop runtime {} with conch sandbox {}", runtimeID, it->second);
    }
    return CollectStatus(futures, "").Then([this]() -> litebus::Future<bool> {
        runtime2sandboxID_.clear();
        runtimeInstanceInfoMap_.clear();
        return true;
    });
}

litebus::Future<::messages::StartInstanceResponse> ConchExecutorProxy::StartInstance(
    const std::shared_ptr<messages::StartInstanceRequest> &request, const std::vector<int> &cardIDs)
{
    return litebus::Async(executor_->GetAID(), &ConchExecutor::StartInstance, request, cardIDs);
}

litebus::Future<Status> ConchExecutorProxy::StopInstance(
    const std::shared_ptr<messages::StopInstanceRequest> &request, bool oomKilled)
{
    return litebus::Async(executor_->GetAID(), &ConchExecutor::StopInstance, request, oomKilled);
}

litebus::Future<messages::SnapshotRuntimeResponse> ConchExecutorProxy::SnapshotRuntime(
    const std::shared_ptr<messages::SnapshotRuntimeRequest> &request)
{
    return litebus::Async(executor_->GetAID(), &ConchExecutor::SnapshotRuntime, request);
}

litebus::Future<std::map<std::string, messages::RuntimeInstanceInfo>> ConchExecutorProxy::GetRuntimeInstanceInfos()
{
    return litebus::Async(executor_->GetAID(), &ConchExecutor::GetRuntimeInstanceInfos);
}
}  // namespace functionsystem::runtime_manager
