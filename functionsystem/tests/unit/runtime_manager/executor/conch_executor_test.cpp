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

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#include <thread>

#include "common/constants/constants.h"
#include "common/resource_view/resource_type.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "runtime_manager/executor/conch_executor.h"
#include "runtime_manager/utils/utils.h"
#include "utils/future_test_helper.h"
#include "utils/os_utils.hpp"

using namespace functionsystem;
using namespace functionsystem::runtime_manager;
using namespace functionsystem::test;
using functionsystem::resource_view::CPU_RESOURCE_NAME;
using functionsystem::resource_view::MEMORY_RESOURCE_NAME;
using functionsystem::resource_view::ValueType;
using testing::HasSubstr;

// Minimal one-shot conchd UDS stub: accepts a single connection, drains one request
// (content-length framed) and answers with the canned raw HTTP response. Used to exercise
// CreateSandbox success parsing and the DELETE 404 idempotency without a real conchd.
class FakeConchUdsServer {
public:
    explicit FakeConchUdsServer(const std::string &path) : path_(path)
    {
        listenFd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (listenFd_ < 0) {
            return;
        }
        (void)::unlink(path_.c_str());
        struct sockaddr_un addr;
        (void)memset(&addr, 0, sizeof(addr));
        addr.sun_family = AF_UNIX;
        (void)strncpy(addr.sun_path, path_.c_str(), sizeof(addr.sun_path) - 1);
        if (::bind(listenFd_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0 ||
            ::listen(listenFd_, 1) != 0) {
            (void)::close(listenFd_);
            listenFd_ = -1;
            return;
        }
        serveThread_ = std::thread([this] { Serve(); });
    }

    ~FakeConchUdsServer()
    {
        stop_ = true;
        if (listenFd_ >= 0) {
            (void)::shutdown(listenFd_, SHUT_RDWR);
            (void)::close(listenFd_);
        }
        if (serveThread_.joinable()) {
            serveThread_.join();
        }
        (void)::unlink(path_.c_str());
    }

    void SetResponse(const std::string &rawResponse)
    {
        response_ = rawResponse;
    }

private:
    void Serve()
    {
        int fd = ::accept(listenFd_, nullptr, nullptr);
        if (fd < 0) {
            return;
        }
        std::string req;
        char buf[4096];
        size_t contentLength = 0;
        bool headerDone = false;
        while (!stop_) {
            ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
            if (n <= 0) {
                break;
            }
            req.append(buf, n);
            if (!headerDone) {
                size_t he = req.find("\r\n\r\n");
                if (he == std::string::npos) {
                    continue;
                }
                headerDone = true;
                std::string lower = req.substr(0, he);
                std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
                size_t cl = lower.find("content-length:");
                if (cl != std::string::npos) {
                    contentLength = std::stoul(req.substr(cl + strlen("content-length:")));
                }
            }
            if (headerDone && (contentLength == 0 ||
                               req.size() >= req.find("\r\n\r\n") + 4 + contentLength)) {
                break;
            }
        }
        if (!response_.empty()) {
            (void)::send(fd, response_.data(), response_.size(), 0);
        }
        (void)::close(fd);
    }

    std::string path_;
    std::string response_;
    int listenFd_{-1};
    bool stop_{false};
    std::thread serveThread_;
};

// Exposes ConchExecutor's private transport/body helpers and protected config_ for
// direct testing. The unit-test targets compile with -fno-access-control (see
// functionsystem/tests/unit/CMakeLists.txt and BUILD.bazel), so no friend declaration
// is needed in the production header.
namespace functionsystem::runtime_manager {

class MockConchExecutor : public ConchExecutor {
public:
    MockConchExecutor(const std::string &name, const litebus::AID &functionAgentAID)
        : ConchExecutor(name, functionAgentAID)
    {
    }

    // Test-only accessors for the protected Executor::config_ — the fixture does not
    // inherit Executor, so it must not touch the member directly.
    void SetConfigForTest(const RuntimeConfig &cfg)
    {
        config_ = cfg;
    }

    const RuntimeConfig &TestConfig() const
    {
        return config_;
    }

    void TestParseResponse(litebus::Promise<nlohmann::json> promise, std::string response)
    {
        ParseResponse(promise, response);
    }

    int TestConnectUdsSocket(const std::string &socketPath)
    {
        return ConnectUdsSocket(socketPath);
    }

    std::string TestBuildUdsHttpRequest(const std::string &method, const std::string &path, const std::string &body)
    {
        return BuildUdsHttpRequest(method, path, body);
    }

    nlohmann::json TestBuildCreateBody(const std::shared_ptr<functionsystem::messages::StartInstanceRequest> &request,
        const std::shared_ptr<runtime::v1::StartRequest> &start)
    {
        return BuildCreateBody(request, start);
    }

    litebus::Future<runtime::v1::StartResponse> TestCreateSandbox(
        const std::shared_ptr<functionsystem::messages::StartInstanceRequest> &request,
        const std::shared_ptr<runtime::v1::StartRequest> &start)
    {
        return CreateSandbox(request, start);
    }

    litebus::Future<runtime::v1::DeleteResponse> TestDoDeleteSandbox(
        const std::shared_ptr<runtime::v1::DeleteRequest> &req)
    {
        return DoDeleteSandbox(req);
    }

    void SetRuntimeToSandboxID(const std::string &runtimeID, const std::string &sandboxID)
    {
        runtime2sandboxID_[runtimeID] = sandboxID;
    }

    std::string GetSandboxIDByRuntimeID(const std::string &runtimeID) const
    {
        auto it = runtime2sandboxID_.find(runtimeID);
        return it == runtime2sandboxID_.end() ? "" : it->second;
    }

    std::string GetDomainByRuntimeID(const std::string &runtimeID) const
    {
        auto it = runtime2sandboxIP_.find(runtimeID);
        return it == runtime2sandboxIP_.end() ? "" : it->second;
    }

    std::string GetTokenByRuntimeID(const std::string &runtimeID) const
    {
        auto it = runtime2conchToken_.find(runtimeID);
        return it == runtime2conchToken_.end() ? "" : it->second;
    }
};

}  // namespace functionsystem::runtime_manager

class ConchExecutorTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        executor_ = std::make_shared<MockConchExecutor>("TestConchExecutor",
            litebus::AID("FunctionAgent", "127.0.0.1:8080"));

        testDeployDir_ = "/tmp/test-conch-executor";
        litebus::os::Mkdir(testDeployDir_);
        litebus::os::Mkdir(testDeployDir_ + "/layer/func");
        TouchFile(testDeployDir_ + "/layer/func/funcObj");

        RuntimeConfig config;
        config.runtimePath = "/tmp";
        config.runtimeLogPath = "/tmp/logs";
        config.runtimeStdLogDir = "std";
        config.conchSocketPath = "/tmp/test-conch-executor/conchd.sock";
        executor_->SetConfigForTest(config);
    }

    void TearDown() override
    {
        litebus::os::Rmdir(testDeployDir_);
    }

    static void TouchFile(const std::string &path)
    {
        FILE *f = fopen(path.c_str(), "w");
        if (f != nullptr) {
            (void)fclose(f);
        }
    }

    std::shared_ptr<functionsystem::messages::StartInstanceRequest> GenStartInstanceRequest(
        const std::string &language = "python3")
    {
        auto request = std::make_shared<functionsystem::messages::StartInstanceRequest>();
        request->set_type(static_cast<int32_t>(EXECUTOR_TYPE::CONCH));

        auto runtimeInfo = request->mutable_runtimeinstanceinfo();
        runtimeInfo->set_requestid("test_request_id");
        runtimeInfo->set_instanceid("test_instance_id");
        runtimeInfo->set_traceid("test_trace_id");
        runtimeInfo->set_runtimeid("test_runtime_id");

        auto runtimeConfig = runtimeInfo->mutable_runtimeconfig();
        runtimeConfig->set_language(language);

        auto deployConfig = runtimeInfo->mutable_deploymentconfig();
        deployConfig->set_objectid("test_object_id");
        deployConfig->set_bucketid("test_bucket_id");
        deployConfig->set_deploydir(testDeployDir_);
        deployConfig->set_storagetype("local");

        auto containerInfo = runtimeInfo->mutable_container();
        containerInfo->set_mountpoint("/opt/func");

        return request;
    }

    // Populate CPU/MEMORY scalar resources and the rootfs / bootstrap fields the
    // BuildCreateBody tests exercise.
    void FillCreateInputs(const std::shared_ptr<functionsystem::messages::StartInstanceRequest> &request,
        double cpuValue, double cpuLimit, double memValue, double memLimit,
        const std::string &rootfsJson = "", const std::string &bootstrapRoot = "")
    {
        auto runtimeInfo = request->mutable_runtimeinstanceinfo();
        auto resources = runtimeInfo->mutable_runtimeconfig()->mutable_resources()->mutable_resources();
        auto &cpuRes = (*resources)[CPU_RESOURCE_NAME];
        cpuRes.set_type(ValueType::Value_Type_SCALAR);
        cpuRes.mutable_scalar()->set_value(cpuValue);
        cpuRes.mutable_scalar()->set_limit(cpuLimit);
        auto &memRes = (*resources)[MEMORY_RESOURCE_NAME];
        memRes.set_type(ValueType::Value_Type_SCALAR);
        memRes.mutable_scalar()->set_value(memValue);
        memRes.mutable_scalar()->set_limit(memLimit);

        auto opts = runtimeInfo->mutable_deploymentconfig()->mutable_deployoptions();
        if (!rootfsJson.empty()) {
            (*opts)[CONTAINER_ROOTFS] = rootfsJson;
        }
        if (!bootstrapRoot.empty()) {
            auto bc = runtimeInfo->mutable_bootstrapconfig();
            bc->set_type("path");
            bc->set_root(bootstrapRoot);
        }
    }

    std::shared_ptr<runtime::v1::StartRequest> GenStartRequestWithEnvs(
        const std::map<std::string, std::string> &envs = {})
    {
        auto start = std::make_shared<runtime::v1::StartRequest>();
        auto startEnvs = start->mutable_envs();
        for (const auto &kv : envs) {
            (*startEnvs)[kv.first] = kv.second;
        }
        return start;
    }

    std::shared_ptr<MockConchExecutor> executor_;
    std::string testDeployDir_;
};

// ParseResponse: conchd error model + 204 semantics

TEST_F(ConchExecutorTest, ParseResponse_ValidJson)
{
    litebus::Promise<nlohmann::json> promise;
    auto future = promise.GetFuture();
    std::string resp = "HTTP/1.1 200 OK\r\nContent-Length: 7\r\n\r\n{\"ok\":1}";
    executor_->TestParseResponse(promise, resp);
    ASSERT_AWAIT_READY(future);
    EXPECT_EQ(future.Get().value("ok", 0), 1);
}

TEST_F(ConchExecutorTest, ParseResponse_Empty204BodyResolvesEmptyObject)
{
    // conchd DELETE returns 204 with an empty body: that is success, not a parse failure.
    litebus::Promise<nlohmann::json> promise;
    auto future = promise.GetFuture();
    std::string resp = "HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n\r\n";
    executor_->TestParseResponse(promise, resp);
    ASSERT_AWAIT_READY(future);
    EXPECT_TRUE(future.Get().is_object());
    EXPECT_TRUE(future.Get().empty());
}

TEST_F(ConchExecutorTest, ParseResponse_Non2xxInjectsHttpStatus)
{
    // conchd failure model: {"status":"error","code":...,"error":...} with a non-2xx status;
    // ParseResponse resolves it (instead of failing) with __http_status injected so callers
    // apply operation-specific semantics (DELETE 404 == idempotent success).
    litebus::Promise<nlohmann::json> promise;
    auto future = promise.GetFuture();
    std::string body = R"({"status":"error","code":"sandbox.not_found","error":"sandbox missing"})";
    std::string resp = "HTTP/1.1 404 Not Found\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body;
    executor_->TestParseResponse(promise, resp);
    ASSERT_AWAIT_READY(future);
    auto json = future.Get();
    EXPECT_EQ(json.value("__http_status", 0), 404);
    EXPECT_EQ(json.value("code", ""), "sandbox.not_found");
    EXPECT_EQ(json.value("error", ""), "sandbox missing");
}

TEST_F(ConchExecutorTest, ParseResponse_InvalidJsonFails)
{
    litebus::Promise<nlohmann::json> promise;
    auto future = promise.GetFuture();
    std::string resp = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nnot{}";
    executor_->TestParseResponse(promise, resp);
    ASSERT_AWAIT_SET(future);
    EXPECT_TRUE(future.IsError());
}

TEST_F(ConchExecutorTest, ParseResponse_NoHeaderSeparatorFails)
{
    litebus::Promise<nlohmann::json> promise;
    auto future = promise.GetFuture();
    executor_->TestParseResponse(promise, "garbage-without-separator");
    ASSERT_AWAIT_SET(future);
    EXPECT_TRUE(future.IsError());
}

// transport basics (unchanged semantics)

TEST_F(ConchExecutorTest, ConnectUdsSocket_InvalidPath)
{
    EXPECT_LT(executor_->TestConnectUdsSocket(""), 0);
}

TEST_F(ConchExecutorTest, ConnectUdsSocket_PathTooLong)
{
    std::string longPath(200, 'a');
    EXPECT_LT(executor_->TestConnectUdsSocket(longPath), 0);
}

TEST_F(ConchExecutorTest, ConnectUdsSocket_NoServer)
{
    EXPECT_LT(executor_->TestConnectUdsSocket("/tmp/test-conch-executor/nonexistent.sock"), 0);
}

TEST_F(ConchExecutorTest, BuildUdsHttpRequest)
{
    auto req = executor_->TestBuildUdsHttpRequest("POST", "/api/v1/sandboxes", "{\"a\":1}");
    EXPECT_THAT(req, HasSubstr("POST /api/v1/sandboxes HTTP/1.1\r\n"));
    EXPECT_THAT(req, HasSubstr("Content-Length: 7\r\n"));
    EXPECT_THAT(req, HasSubstr("{\"a\":1}"));
}

// BuildCreateBody: conchd flat schema conversion

TEST_F(ConchExecutorTest, BuildCreateBody_Defaults)
{
    auto request = GenStartInstanceRequest();
    FillCreateInputs(request, 1000, 0, 2048, 0,
        R"({"runtime":"conch","type":"image","imageurl":"localhost/conch/python:latest"})", "");
    auto start = GenStartRequestWithEnvs({{"YR_SERVER_ADDRESS", "127.0.0.1:22773"}});

    auto body = executor_->TestBuildCreateBody(request, start);
    EXPECT_EQ(body.value("template_name", ""), "localhost/conch/python:latest");
    EXPECT_EQ(body.value("vcpu_num", 0), 1);   // 1000m → 1 vCPU
    EXPECT_EQ(body.value("vcpu_max", 0), 1);   // no limit → max = num
    EXPECT_EQ(body.value("ram_mb", 0), 2048);
    EXPECT_EQ(body.value("env", nlohmann::json::object()).value("YR_SERVER_ADDRESS", ""),
        "127.0.0.1:22773");
    EXPECT_TRUE(body.contains("network"));
    EXPECT_EQ(body.value("network", nlohmann::json::object()).value("allow_internet_access", false), true);
    EXPECT_FALSE(body.contains("sandbox_runtime"));  // jiuwenbox routing field removed
    EXPECT_FALSE(body.contains("policy"));           // jiuwenbox policy wrapper removed
}

TEST_F(ConchExecutorTest, BuildCreateBody_VcpuCeilAndLimit)
{
    auto request = GenStartInstanceRequest();
    // request 2500m → ceil(2.5) = 3 vCPU; limit 6000m → vcpu_max 6
    FillCreateInputs(request, 2500, 6000, 512, 0, R"({"imageurl":""})", "");
    auto start = GenStartRequestWithEnvs();

    auto body = executor_->TestBuildCreateBody(request, start);
    EXPECT_EQ(body.value("vcpu_num", 0), 3);
    EXPECT_EQ(body.value("vcpu_max", 0), 6);
    EXPECT_EQ(body.value("ram_mb", 0), 512);
    // empty template_name omitted: conchd falls back to sandbox.default_spec
    EXPECT_FALSE(body.contains("template_name"));
}

TEST_F(ConchExecutorTest, BuildCreateBody_LimitBelowRequestClampsMax)
{
    auto request = GenStartInstanceRequest();
    FillCreateInputs(request, 4000, 2000, 1024, 0, "", "");
    auto start = GenStartRequestWithEnvs();

    auto body = executor_->TestBuildCreateBody(request, start);
    // vcpu_max must never be smaller than vcpu_num (conchd rejects it otherwise).
    EXPECT_EQ(body.value("vcpu_num", 0), 4);
    EXPECT_GE(body.value("vcpu_max", 0), body.value("vcpu_num", 0));
    EXPECT_EQ(body.value("vcpu_max", 0), 4);
}

TEST_F(ConchExecutorTest, BuildCreateBody_LargeEnvDropped)
{
    auto request = GenStartInstanceRequest();
    FillCreateInputs(request, 1000, 0, 2048, 0, "", "");
    // Guest init payload budget is 16 KiB (sandbox_id + token + network + env); the executor
    // drops oversized env instead of failing the create.
    auto start = GenStartRequestWithEnvs({{"BIG", std::string(13 * 1024, 'x')}});
    auto body = executor_->TestBuildCreateBody(request, start);
    EXPECT_TRUE(body.value("env", nlohmann::json::object()).empty());
}

TEST_F(ConchExecutorTest, BuildCreateBody_BootstrapRootMounted)
{
    auto request = GenStartInstanceRequest();
    FillCreateInputs(request, 1000, 0, 2048, 0, "", testDeployDir_);
    auto start = GenStartRequestWithEnvs();

    auto body = executor_->TestBuildCreateBody(request, start);
    auto mounts = body.value("volumeMounts", nlohmann::json::array());
    ASSERT_FALSE(mounts.empty());
    EXPECT_EQ(mounts[0].value("source", ""), testDeployDir_);
    EXPECT_EQ(mounts[0].value("path", ""), "/__yuanrong");
    EXPECT_EQ(mounts[0].value("readonly", true), false);
}

// CreateSandbox against a fake conchd

TEST_F(ConchExecutorTest, CreateSandbox_ParsesConchdResponse)
{
    std::string body = R"({"sandboxID":"sb-1","domain":"192.0.2.10",)"
                       R"("conchInitAccessToken":"tok-1","templateID":"sha256:abc"})";
    FakeConchUdsServer server(executor_->TestConfig().conchSocketPath);
    server.SetResponse("HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body);

    auto request = GenStartInstanceRequest();
    request->mutable_runtimeinstanceinfo()->set_runtimeid("rt-1");
    auto start = GenStartRequestWithEnvs();

    auto future = executor_->TestCreateSandbox(request, start);
    ASSERT_AWAIT_READY(future);
    auto rsp = future.Get();
    EXPECT_EQ(rsp.code(), 0);
    EXPECT_EQ(rsp.id(), "sb-1");
    EXPECT_EQ(executor_->GetSandboxIDByRuntimeID("rt-1"), "sb-1");
    EXPECT_EQ(executor_->GetDomainByRuntimeID("rt-1"), "192.0.2.10");
    EXPECT_EQ(executor_->GetTokenByRuntimeID("rt-1"), "tok-1");
}

TEST_F(ConchExecutorTest, CreateSandbox_ErrorModelSurfacesDetail)
{
    std::string body = R"({"status":"error","code":"template.not_found","error":"template missing"})";
    FakeConchUdsServer server(executor_->TestConfig().conchSocketPath);
    server.SetResponse("HTTP/1.1 404 Not Found\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body);

    auto request = GenStartInstanceRequest();
    request->mutable_runtimeinstanceinfo()->set_runtimeid("rt-2");
    auto start = GenStartRequestWithEnvs();

    auto future = executor_->TestCreateSandbox(request, start);
    ASSERT_AWAIT_READY(future);
    auto rsp = future.Get();
    EXPECT_NE(rsp.code(), 0);
    EXPECT_THAT(rsp.message(), HasSubstr("template missing"));
    EXPECT_EQ(executor_->GetSandboxIDByRuntimeID("rt-2"), "");  // no orphan mapping
}

TEST_F(ConchExecutorTest, CreateSandbox_MemoryAdmission429)
{
    std::string body = R"({"status":"error","code":"host.memory_limit","error":"memory overcommit"})";
    FakeConchUdsServer server(executor_->TestConfig().conchSocketPath);
    server.SetResponse("HTTP/1.1 429 Too Many Requests\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body);

    auto request = GenStartInstanceRequest();
    request->mutable_runtimeinstanceinfo()->set_runtimeid("rt-3");
    auto start = GenStartRequestWithEnvs();

    auto future = executor_->TestCreateSandbox(request, start);
    ASSERT_AWAIT_READY(future);
    auto rsp = future.Get();
    EXPECT_NE(rsp.code(), 0);
    EXPECT_THAT(rsp.message(), HasSubstr("memory overcommit"));
}

// delete idempotency

TEST_F(ConchExecutorTest, DoDeleteSandbox_404IsIdempotentSuccess)
{
    // conchd DELETE is not idempotent (404 for missing target); the executor maps 404 to
    // success so retry paths converge.
    FakeConchUdsServer server(executor_->TestConfig().conchSocketPath);
    server.SetResponse("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");

    auto req = std::make_shared<runtime::v1::DeleteRequest>();
    req->set_id("sb-gone");
    auto future = executor_->TestDoDeleteSandbox(req);
    ASSERT_AWAIT_READY(future);
    EXPECT_FALSE(future.IsError());
}

TEST_F(ConchExecutorTest, DoDeleteSandbox_204Succeeds)
{
    FakeConchUdsServer server(executor_->TestConfig().conchSocketPath);
    server.SetResponse("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n\r\n");

    auto req = std::make_shared<runtime::v1::DeleteRequest>();
    req->set_id("sb-1");
    auto future = executor_->TestDoDeleteSandbox(req);
    ASSERT_AWAIT_READY(future);
    EXPECT_FALSE(future.IsError());
}

TEST_F(ConchExecutorTest, DoDeleteSandbox_OtherErrorFails)
{
    FakeConchUdsServer server(executor_->TestConfig().conchSocketPath);
    server.SetResponse("HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n");

    auto req = std::make_shared<runtime::v1::DeleteRequest>();
    req->set_id("sb-err");
    auto future = executor_->TestDoDeleteSandbox(req);
    ASSERT_AWAIT_SET(future);
    EXPECT_TRUE(future.IsError());
}

// StopInstance failure path: mapping always cleaned

TEST_F(ConchExecutorTest, StopInstance_CleansUpMappingsOnDeleteFailure)
{
    // No conchd listening: DoDeleteSandbox fails and StopInstance resolves to an error while
    // the runtime→sandbox mapping is cleared regardless (no orphan mapping leaks).
    std::string runtimeID = "test_runtime_id_success";
    executor_->SetRuntimeToSandboxID(runtimeID, "sandbox_success_123");

    auto request = std::make_shared<functionsystem::messages::StopInstanceRequest>();
    request->set_runtimeid(runtimeID);
    request->set_requestid("test_stop_request_id");
    request->set_traceid("test_stop_trace_id");
    request->set_type(static_cast<int32_t>(EXECUTOR_TYPE::CONCH));
    request->set_executortype(static_cast<int32_t>(EXECUTOR_TYPE::CONCH));

    auto statusFuture = executor_->StopInstance(request, false);
    ASSERT_AWAIT_READY(statusFuture);
    auto status = statusFuture.Get();
    EXPECT_EQ(status.StatusCode(), StatusCode::ERR_INNER_COMMUNICATION);
    EXPECT_EQ(executor_->GetSandboxIDByRuntimeID(runtimeID), "");
}

TEST_F(ConchExecutorTest, StopInstance_RuntimeNotExists)
{
    auto request = std::make_shared<functionsystem::messages::StopInstanceRequest>();
    request->set_runtimeid("nonexistent_runtime_id");
    request->set_requestid("r");
    request->set_traceid("t");
    request->set_type(static_cast<int32_t>(EXECUTOR_TYPE::CONCH));

    auto statusFuture = executor_->StopInstance(request, false);
    ASSERT_AWAIT_READY(statusFuture);
    EXPECT_EQ(statusFuture.Get().StatusCode(), StatusCode::SUCCESS);
}

// unchanged simple behaviors

TEST_F(ConchExecutorTest, SnapshotRuntime_Unsupported)
{
    auto request = std::make_shared<functionsystem::messages::SnapshotRuntimeRequest>();
    request->set_requestid("test_snapshot_request_id");
    request->set_runtimeid("test_runtime_id");

    auto responseFuture = executor_->SnapshotRuntime(request);
    ASSERT_AWAIT_READY(responseFuture);
    auto response = responseFuture.Get();
    EXPECT_EQ(response.code(), static_cast<int32_t>(StatusCode::GRPC_UNIMPLEMENTED));
    EXPECT_THAT(response.message(), HasSubstr("not supported"));
    EXPECT_EQ(response.requestid(), "test_snapshot_request_id");
}

TEST_F(ConchExecutorTest, UpdateCredForRuntime)
{
    auto request = std::make_shared<functionsystem::messages::UpdateCredRequest>();
    request->set_requestid("test_update_cred_request_id");
    request->set_runtimeid("test_runtime_id");
    request->set_token("tok");
    request->set_salt("salt");

    auto responseFuture = executor_->UpdateCredForRuntime(request);
    ASSERT_AWAIT_READY(responseFuture);
    auto response = responseFuture.Get();
    EXPECT_EQ(response.code(), 0);
    EXPECT_EQ(response.requestid(), "test_update_cred_request_id");
}

TEST_F(ConchExecutorTest, IsRuntimeActive_AddAndRemove)
{
    executor_->SetRuntimeToSandboxID("rt-a", "sb-a");
    EXPECT_TRUE(executor_->IsRuntimeActive("rt-a"));
    EXPECT_FALSE(executor_->IsRuntimeActive("rt-b"));
}
