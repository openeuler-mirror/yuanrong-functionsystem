/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025. All rights reserved.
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

#include <gtest/gtest.h>

#include <utility>

#include "common/service_json/service_json.h"
#include "common/service_json/service_metadata.h"
#include "common/service_json/service_handler.h"

using namespace functionsystem::service_json;

namespace functionsystem::test {
class DISABLED_ServiceJsonTest : public ::testing::Test {};

TEST_F(DISABLED_ServiceJsonTest, ParseCodePathTest)
{
    // absulote code path
    std::string codePath = "/home/";
    std::string yamlDir = "/home/";
    std::string yamlPath = yamlDir + "xx.yaml";

    auto ret = ParseCodePath(codePath, yamlPath);
    EXPECT_EQ(ret, codePath);

    // relative code path
    codePath = "relative/";

    ret = ParseCodePath(codePath, yamlPath);
    EXPECT_EQ(ret, litebus::os::Join(yamlDir, codePath));
}

TEST_F(DISABLED_ServiceJsonTest, ExtendedTimeoutTest)
{
    ActorBuilder actorBuilder("test");
    FunctionConfig functionConfig;
    EXPECT_TRUE(actorBuilder.ExtendedTimeout(functionConfig).empty());
    EXPECT_EQ(actorBuilder.Handler(), "fusion_computation_handler.fusion_computation_handler");

    std::string ret = actorBuilder.GetDefaultHandler("", "yrlib_handler.call");
    EXPECT_EQ(ret, "yrlib_handler.call");

    std::string ret1 = actorBuilder.GetDefaultHandler("yrlib_handler.init", "yrlib_handler.call");
    EXPECT_EQ(ret1, "yrlib_handler.init");

    ServiceInfo serviceInfo;

    auto meta = functionsystem::service_json::BuildFunctionMeta(serviceInfo, functionConfig, "functiontest", "/temp");
}

TEST_F(DISABLED_ServiceJsonTest, CheckNameTest)
{
    bool retEmpty = CheckName("", ".*", 0, 100);
    EXPECT_FALSE(retEmpty);

    bool retNameNotMatch = CheckName("1", "0", 0, 100);
    EXPECT_FALSE(retNameNotMatch);

    bool retWrongSize = CheckName("1", "1", 1, 0);
    EXPECT_FALSE(retWrongSize);
}

TEST_F(DISABLED_ServiceJsonTest, CheckServiceNameTest)
{
    bool retEmpty = CheckServiceName("");
    EXPECT_FALSE(retEmpty);

    bool ret = CheckServiceName("11");
    EXPECT_TRUE(ret);
}

TEST_F(DISABLED_ServiceJsonTest, CheckKindTest)
{
    bool retEmpty = CheckKind("");
    EXPECT_FALSE(retEmpty);

    bool ret = CheckKind("faas");
    EXPECT_TRUE(ret);
}

TEST_F(DISABLED_ServiceJsonTest, CheckFunctionNameTest)
{
    bool retEmpty = CheckFunctionName("");
    EXPECT_FALSE(retEmpty);

    bool ret = CheckFunctionName("faas");
    EXPECT_TRUE(ret);
}

TEST_F(DISABLED_ServiceJsonTest, CheckRuntimeTest)
{
    bool retEmpty = CheckRuntime("");
    EXPECT_FALSE(retEmpty);

    bool ret = CheckRuntime("cpp11");
    EXPECT_TRUE(ret);
}

TEST_F(DISABLED_ServiceJsonTest, CheckCPUAndMemorySize)
{
    bool retCpuFailed = CheckCPUAndMemorySize(0, 500);
    EXPECT_TRUE(retCpuFailed);

    retCpuFailed = CheckCPUAndMemorySize(-1, 500);
    EXPECT_FALSE(retCpuFailed);

    bool retMemFailed = CheckCPUAndMemorySize(500, 16001);
    EXPECT_FALSE(retMemFailed);

    bool ret = CheckCPUAndMemorySize(600, 600);
    EXPECT_TRUE(ret);
}

TEST_F(DISABLED_ServiceJsonTest, CheckEnvTest)
{
    std::unordered_map<std::string, std::string> envs = { { "FAAS_FUNCTION_NAME", "" } };
    bool ret = CheckEnv(envs);
    EXPECT_FALSE(ret);

    std::unordered_map<std::string, std::string> envs1 = { { "test", "" } };
    bool ret1 = CheckEnv(envs1);
    EXPECT_TRUE(ret1);
    std::string longStr;
    for (int i = 0; i < functionsystem::service_json::ENV_LENGTH_LIMIT; i++) {
        longStr += "a";
    }
    std::unordered_map<std::string, std::string> envs2 = { { "USER_DEFINE", longStr } };
    bool ret2 = CheckEnv(envs2);
    EXPECT_FALSE(ret2);
}

TEST_F(DISABLED_ServiceJsonTest, CheckLayerNameTest)
{
    bool ret = CheckLayerName("");
    EXPECT_FALSE(ret);


    bool ret1 = CheckLayerName("test_+&^");
    EXPECT_FALSE(ret1);

    bool ret2 = CheckLayerName("test");
    EXPECT_TRUE(ret2);
}

TEST_F(DISABLED_ServiceJsonTest, ParseAndCheckLayerVersionTest)
{
    bool ret = ParseAndCheckLayerVersion("");
    EXPECT_FALSE(ret);


    bool ret1 = ParseAndCheckLayerVersion("-1");
    EXPECT_FALSE(ret1);

    bool ret2 = ParseAndCheckLayerVersion("1");
    EXPECT_TRUE(ret2);
}

TEST_F(DISABLED_ServiceJsonTest, CheckFunctionRefLayerTest)
{
    bool ret = CheckFunctionRefLayer("");
    EXPECT_FALSE(ret);


    bool ret1 = CheckFunctionRefLayer(":-1");
    EXPECT_FALSE(ret1);

    bool ret2 = CheckFunctionRefLayer("test:1");
    EXPECT_TRUE(ret2);
}

TEST_F(DISABLED_ServiceJsonTest, CheckFunctionLayersTest)
{
    std::vector<std::string> layers;
    bool ret = CheckFunctionLayers(layers);
    EXPECT_TRUE(ret);
    for (int i = 0; i < 6; i++) {
        layers.emplace_back("1");
    }

    bool ret1 = CheckFunctionLayers(layers);
    EXPECT_FALSE(ret1);

    std::vector<std::string> layers1 = { "test:1" };
    bool ret2 = CheckFunctionLayers(layers1);
    EXPECT_TRUE(ret2);
}

TEST_F(DISABLED_ServiceJsonTest, CheckMinMaxInstanceTest)
{
    bool ret1 = CheckMinInstance(-1);
    EXPECT_FALSE(ret1);

    bool ret2 = CheckMinInstance(1);
    EXPECT_TRUE(ret2);

    bool ret3 = CheckMaxInstance(0);
    EXPECT_FALSE(ret3);

    bool ret4 = CheckMaxInstance(1001);
    EXPECT_FALSE(ret4);

    bool ret5 = CheckMinInstance(100);
    EXPECT_TRUE(ret5);

    bool ret6 = IsMinInstanceLargeThanMaxInstance(2, 1);
    EXPECT_FALSE(ret6);

    bool ret7 = IsMinInstanceLargeThanMaxInstance(1, 2);
    EXPECT_TRUE(ret7);

    bool ret8 = CheckConcurrentNum(0);
    EXPECT_FALSE(ret8);

    bool ret9 = CheckConcurrentNum(101);
    EXPECT_FALSE(ret9);

    bool ret10 = CheckConcurrentNum(11);
    EXPECT_TRUE(ret10);
}

TEST_F(DISABLED_ServiceJsonTest, CheckWorkerConfigTest)
{
    FunctionConfig config{ 1, 1, 100, "handler", "description" };
    bool ret1 = CheckWorkerConfig(config);
    EXPECT_TRUE(ret1);
}

TEST_F(DISABLED_ServiceJsonTest, PackHookHandlerTest)
{
    FunctionHookHandlerConfig config{ "init", "call", "checkpoint", "recover", "shutdown", "signal" };
    auto result = PackHookHandler(config);
    EXPECT_EQ(result["init"], "init");
}

TEST_F(DISABLED_ServiceJsonTest, CheckHookHandlerRegularizationTest)
{
    std::string longStr;
    for (int i = 0; i < 300; i++) {
        longStr += "a";
    }
    bool ret1 = CheckHookHandlerRegularization(longStr, "cpp11");
    EXPECT_FALSE(ret1);

    bool ret2 = CheckHookHandlerRegularization(longStr, "");
    EXPECT_FALSE(ret2);

    bool ret3 = CheckHookHandlerRegularization("test", "java1.8");
    EXPECT_TRUE(ret3);
}

TEST_F(DISABLED_ServiceJsonTest, CheckHookHandlerTest)
{
    FunctionHookHandlerConfig config{ "init", "call", "checkpoint", "recover", "shutdown", "signal" };
    auto result = CheckHookHandler(config, "cpp11");
    EXPECT_FALSE(result);

    FunctionHookHandlerConfig config2{ "init",     "call",  "checkpointrecoversame", "checkpointrecoversame",
        "shutdown", "signal" };

    auto result2 = CheckHookHandler(config2, "cpp11");
    EXPECT_FALSE(result2);
}

TEST_F(DISABLED_ServiceJsonTest, CheckFunctionConfigTest)
{
    FunctionConfig config{ 1, 1, 100, "handler", "description" };
    bool ret1 = CheckFunctionConfig(config);
    EXPECT_FALSE(ret1);
}

TEST_F(DISABLED_ServiceJsonTest, CheckFunctionTest)
{
    FunctionConfig config{ 1, 1, 100, "handler", "description" };
    bool ret1 = CheckFunction("function", config);
    EXPECT_FALSE(ret1);
}

TEST_F(DISABLED_ServiceJsonTest, GetFuncMetaFromServiceYamlTest)
{
    auto functionMeta = GetFuncMetaFromServiceYaml("/faketemp", "/temp");
    EXPECT_FALSE(functionMeta.IsSome());
    functionMeta = GetFuncMetaFromServiceYaml("/tmp/abc.yaml", "/tmp/libyaml_tool.so");
    EXPECT_FALSE(functionMeta.IsSome());
    functionMeta = GetFuncMetaFromServiceYaml("/tmp/services.yaml", "..../tmp/lib.so");
    EXPECT_FALSE(functionMeta.IsSome());
    functionMeta = GetFuncMetaFromServiceYaml("/tmp/services.yaml", "/tmp/libyaml_tool_xxxx.so");
    EXPECT_FALSE(functionMeta.IsSome());
    functionMeta = GetFuncMetaFromServiceYaml("/tmp/services.yaml", "/tmp/libyaml_tool.so");
    EXPECT_EQ(functionMeta.Get().size(), static_cast<uint32_t>(4)) << "Actual: " << functionMeta.Get().size();
}

TEST_F(DISABLED_ServiceJsonTest, CheckServiceInfosTest)
{
    service_json::ServiceInfo serviceInfo;
    serviceInfo.service = "service";
    serviceInfo.kind = "kind";
    serviceInfo.description = "description";
    FunctionConfig config{ 1, 1, 100, "handler", "description" };
    (void)serviceInfo.functions.emplace("funckey", config);

    std::vector<service_json::ServiceInfo> vec;
    vec.push_back(serviceInfo);

    EXPECT_FALSE(CheckServiceInfos(vec));
}

TEST_F(DISABLED_ServiceJsonTest, ParseFunctionHookHandlerConfigTest)
{
    FunctionHookHandlerConfig config;

    nlohmann::json configJson;
    configJson["initHandler"] = "initHandler";
    configJson["callHandler"] = "callHandler";
    configJson["checkpointHandler"] = "checkpointHandler";
    configJson["recoverHandler"] = "recoverHandler";
    configJson["shutdownHandler"] = "shutdownHandler";
    configJson["signalHandler"] = "signalHandler";
    configJson["healthHandler"] = "healthHandler";

    ParseFunctionHookHandlerConfig(config, configJson);

    EXPECT_EQ(config.healthHandler, "healthHandler");
    EXPECT_EQ(config.signalHandler, "signalHandler");
    EXPECT_EQ(config.callHandler, "callHandler");
    EXPECT_EQ(config.checkpointHandler, "checkpointHandler");
    EXPECT_EQ(config.recoverHandler, "recoverHandler");
    EXPECT_EQ(config.shutdownHandler, "shutdownHandler");
    EXPECT_EQ(config.initHandler, "initHandler");
}

TEST_F(DISABLED_ServiceJsonTest, ParseCodeMetaTest)
{
    std::vector<std::string> layers = { "numpy", "pandas" };
    FunctionConfig functionConfig;

    nlohmann::json configJson = { { "layers", layers }, { "storageType", "s3" }, { "codePath", "/temp" } };

    ParseCodeMeta(functionConfig, configJson);
    EXPECT_EQ(functionConfig.storageType, "s3");
    EXPECT_EQ(functionConfig.codePath, "/temp");
}

TEST_F(DISABLED_ServiceJsonTest, ParseEnvMetaTest)
{
    std::unordered_map<std::string, std::string> environment = {
        { "tenantID", "id" },
        { "version", "version" },
    };
    FunctionConfig functionConfig;
    nlohmann::json configJson = { { "encryptedEnvStr", "1222324b3jdjghdfghjert90965" },
                                  { "environment", environment } };

    ParseEnvMeta(functionConfig, configJson);
    EXPECT_EQ(functionConfig.encryptedEnvStr, "1222324b3jdjghdfghjert90965");
    EXPECT_EQ(functionConfig.environment["tenantID"], "id");
}

TEST_F(DISABLED_ServiceJsonTest, ParseInstMetaTest)
{
    FunctionConfig functionConfig;
    nlohmann::json configJson;
    configJson["minInstance"] = "2";
    configJson["maxInstance"] = "2";
    configJson["concurrentNum"] = "100";
    configJson["cacheInstance"] = "100";

    ParseInstMeta(functionConfig, configJson);
    EXPECT_EQ(functionConfig.minInstance, 2);
    EXPECT_EQ(functionConfig.maxInstance, 2);
    EXPECT_EQ(functionConfig.concurrentNum, 100);
    EXPECT_EQ(functionConfig.cacheInstance, 100);
}

TEST_F(DISABLED_ServiceJsonTest, ParseResTest)
{
    std::unordered_map<std::string, std::string> customResources = {
        { "gpu", "10" },
        { "npu", "10" },
    };
    FunctionConfig functionConfig;
    nlohmann::json configJson;
    configJson["cpu"] = "1000";
    configJson["memory"] = "1500";
    configJson["customResources"] = customResources;
    ParseRes(functionConfig, configJson);

    EXPECT_EQ(functionConfig.cpu, 1000);
    EXPECT_EQ(functionConfig.memory, 1500);
}

TEST_F(DISABLED_ServiceJsonTest, ParsefunctionTest)
{
    FunctionConfig functionConfig;
    nlohmann::json configJson;
    configJson["minInstance"] = "2";
    configJson["maxInstance"] = "2";
    configJson["concurrentNum"] = "100";
    configJson["cacheInstance"] = "100";
    configJson["handler"] = "handler";
    configJson["initializer"] = "initializer";
    configJson["initializerTimeout"] = "0";
    configJson["description"] = "description";
    configJson["runtime"] = "cpp11";
    configJson["timeout"] = "900";
    configJson["preStopHandler"] = "prestop";
    configJson["preStopTimeout"] = "3";

    Parsefunction(functionConfig, configJson);
    EXPECT_EQ(functionConfig.minInstance, 2);
    EXPECT_EQ(functionConfig.maxInstance, 2);
    EXPECT_EQ(functionConfig.initializer, "initializer");
    EXPECT_EQ(functionConfig.handler, "handler");
    EXPECT_EQ(functionConfig.prestop, "prestop");
    EXPECT_EQ(functionConfig.preStopTimeout, 3);
}

TEST_F(DISABLED_ServiceJsonTest, ParseDeviceInfo)
{
    DeviceMetaData deviceMetaData;
    nlohmann::json device, h;
    h["model"] = "ascend";
    h["hbm"] = "100";
    h["count"] = "1";
    h["stream"] = "1";
    h["latency"] = "200";
    h["type"] = "NPU";
    device["device"] = h;

    ParseDeviceInfo(deviceMetaData, device);
    EXPECT_EQ(deviceMetaData.model, "ascend");
    EXPECT_EQ(deviceMetaData.hbm, 100);
    EXPECT_EQ(deviceMetaData.count, static_cast<uint32_t>(1));
    EXPECT_EQ(deviceMetaData.stream, static_cast<long unsigned int>(1));
    EXPECT_EQ(deviceMetaData.latency, 200);
    EXPECT_EQ(deviceMetaData.type, "NPU");
}

TEST_F(DISABLED_ServiceJsonTest, ParseServiceInfoTest)
{
    std::vector<service_json::ServiceInfo> vec;
    FunctionConfig config{ 1, 1, 100, "handler", "description" };
    std::unordered_map<std::string, FunctionConfig> functions = { { "id", config } };
    nlohmann::json configJson;
    configJson["service"] = "service_test";
    configJson["kind"] = "kind_test";
    configJson["description"] = "description_test";

    nlohmann::json configJsonArray = nlohmann::json::array();
    configJsonArray.push_back(configJson);

    service_json::ServiceInfo serviceInfo;

    ParseServiceInfo(vec, configJsonArray);
    EXPECT_EQ(vec.size(), size_t{1});
    EXPECT_EQ(vec[0].service, "service_test");
    EXPECT_EQ(vec[0].kind, "kind_test");
    EXPECT_EQ(vec[0].description, "description_test");
}

TEST_F(DISABLED_ServiceJsonTest, NameMatchTest)
{
    auto result = NameMatch("test123", "test123");
    EXPECT_TRUE(result);

    auto result2 = NameMatch("test123", "test123567");
    EXPECT_FALSE(result2);
}

TEST(ServiceJsonRuntimeNormalizeTest, BootstrapPreservesPosixCustomRuntime)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", POSIX_CUSTOM_RUNTIME_VERSION},
        {"rootfs", {{"runtime", "runsc"}, {"type", "image"}, {"imageurl", "runtime:latest"}}},
        {"bootstrap", {{"type", "path"}, {"root", "/"}, {"entrypoint", "rrt-runtime"}}}
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", ACTOR},
        {"functions", {{"rrt", function}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

    ASSERT_TRUE(serviceInfos.IsSome());
    ASSERT_EQ(serviceInfos.Get().size(), 1U);
    EXPECT_EQ(serviceInfos.Get()[0].functions.at("rrt").runtime, POSIX_CUSTOM_RUNTIME_VERSION);
}

TEST(ServiceJsonRuntimeNormalizeTest, BootstrapRuntimeIsValidatedBeforeParseSuccess)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"rootfs", {{"runtime", "runsc"}, {"type", "image"}, {"imageurl", "runtime:latest"}}},
        {"bootstrap", {{"type", "path"}, {"root", "/"}, {"entrypoint", "rrt-runtime"}}}
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", ACTOR},
        {"functions", {{"rrt", function}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

    EXPECT_TRUE(serviceInfos.IsNone());
}

TEST(ServiceJsonRuntimeNormalizeTest, Java17AndJava21RuntimeAreAccepted)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        nlohmann::json function = {
            {"timeout", "900"},
            {"cpu", "500"},
            {"memory", "500"},
            {"runtime", runtime}
        };
        nlohmann::json service = {
            {"service", "defaultservice"},
            {"kind", FAAS},
            {"functions", {{"javafunc", function}}}
        };

        auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

        ASSERT_TRUE(serviceInfos.IsSome()) << "runtime " << runtime << " should be accepted";
        ASSERT_EQ(serviceInfos.Get().size(), 1U);
        EXPECT_EQ(serviceInfos.Get()[0].functions.at("javafunc").runtime, runtime);
    }
}

TEST(ServiceJsonRuntimeNormalizeTest, UnknownJavaRuntimeIsStillRejected)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", "java8"}
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", FAAS},
        {"functions", {{"javafunc", function}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

    EXPECT_TRUE(serviceInfos.IsNone());
}

TEST(ServiceJsonRuntimeCheckTest, CheckRuntimeAcceptsJava17AndJava21)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        EXPECT_TRUE(CheckRuntime(runtime)) << "runtime: " << runtime;
    }
    for (const auto &runtime : { "", "java", "java8", "java18", "java22", "jdk17", "jdk21", "java17 ", "java-21" }) {
        EXPECT_FALSE(CheckRuntime(runtime)) << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, SupportedRuntimesRemainAccepted)
{
    const std::vector<std::string> supported = {
        CPP_RUNTIME_VERSION,      JAVA_RUNTIME_VERSION,      JAVA11_RUNTIME_VERSION,   JAVA17_RUNTIME_VERSION,
        JAVA21_RUNTIME_VERSION,   PYTHON_RUNTIME_VERSION,    PYTHON3_RUNTIME_VERSION,  PYTHON36_RUNTIME_VERSION,
        PYTHON38_RUNTIME_VERSION, PYTHON311_RUNTIME_VERSION, PYTHON314_RUNTIME_VERSION, GO_RUNTIME_VERSION,
        POSIX_CUSTOM_RUNTIME_VERSION, RUST_RUNTIME_VERSION
    };
    for (const auto &runtime : supported) {
        EXPECT_TRUE(CheckRuntime(runtime)) << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, CheckFunctionConfigAcceptsJava17AndJava21)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        FunctionConfig config;
        config.runtime = runtime;
        config.cpu = 500;
        config.memory = 500;
        config.handler = "handler.myhandler";
        EXPECT_TRUE(CheckFunctionConfig(config)) << "runtime: " << runtime;
        EXPECT_TRUE(CheckFunction("javafunc", config)) << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, Java17AndJava21AcceptedForAllKinds)
{
    const std::vector<std::string> kinds = { FAAS, YR_LIB, CUSTOM, POSIX_RUNTIME_CUSTOM };
    for (const auto &kind : kinds) {
        for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
            nlohmann::json function = {
                {"timeout", "900"},
                {"cpu", "500"},
                {"memory", "500"},
                {"runtime", runtime}
            };
            nlohmann::json service = {
                {"service", "defaultservice"},
                {"kind", kind},
                {"functions", {{"javafunc", function}}}
            };

            auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

            ASSERT_TRUE(serviceInfos.IsSome()) << "kind: " << kind << ", runtime: " << runtime;
            ASSERT_EQ(serviceInfos.Get().size(), 1U);
            EXPECT_EQ(serviceInfos.Get()[0].kind, kind);
            EXPECT_EQ(serviceInfos.Get()[0].functions.at("javafunc").runtime, runtime);
        }
    }
}

TEST(ServiceJsonRuntimeCheckTest, Java17AndJava21CanShareServiceWithOtherRuntimes)
{
    auto makeFunction = [](const std::string &runtime) {
        return nlohmann::json{ { "timeout", "900" }, { "cpu", "500" }, { "memory", "500" }, { "runtime", runtime } };
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", YR_LIB},
        {"functions",
         {{"java17func", makeFunction(JAVA17_RUNTIME_VERSION)},
          {"java21func", makeFunction(JAVA21_RUNTIME_VERSION)},
          {"java18func", makeFunction(JAVA_RUNTIME_VERSION)},
          {"pythonfunc", makeFunction(PYTHON38_RUNTIME_VERSION)}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

    ASSERT_TRUE(serviceInfos.IsSome());
    ASSERT_EQ(serviceInfos.Get().size(), 1U);
    const auto &functions = serviceInfos.Get()[0].functions;
    ASSERT_EQ(functions.size(), 4U);
    EXPECT_EQ(functions.at("java17func").runtime, JAVA17_RUNTIME_VERSION);
    EXPECT_EQ(functions.at("java21func").runtime, JAVA21_RUNTIME_VERSION);
    EXPECT_EQ(functions.at("java18func").runtime, JAVA_RUNTIME_VERSION);
    EXPECT_EQ(functions.at("pythonfunc").runtime, PYTHON38_RUNTIME_VERSION);
}

TEST(ServiceJsonRuntimeCheckTest, InvalidRuntimeRejectsWholeServiceFile)
{
    auto makeFunction = [](const std::string &runtime) {
        return nlohmann::json{ { "timeout", "900" }, { "cpu", "500" }, { "memory", "500" }, { "runtime", runtime } };
    };
    nlohmann::json mixedService = {
        {"service", "defaultservice"},
        {"kind", FAAS},
        {"functions",
         {{"javafunc", makeFunction(JAVA21_RUNTIME_VERSION)}, {"invalidfunc", makeFunction("java22")}}}
    };
    nlohmann::json validService = {
        {"service", "defaultservice"},
        {"kind", FAAS},
        {"functions", {{"javafunc", makeFunction(JAVA17_RUNTIME_VERSION)}}}
    };
    nlohmann::json invalidService = {
        {"service", "secondservice"},
        {"kind", FAAS},
        {"functions", {{"invalidfunc", makeFunction("java8")}}}
    };
    auto mixedServicesArray = nlohmann::json::array({ validService, invalidService });

    EXPECT_TRUE(GetServiceInfosFromJson(nlohmann::json::array({mixedService}).dump()).IsNone());
    EXPECT_TRUE(GetServiceInfosFromJson(mixedServicesArray.dump()).IsNone());
}

TEST(ServiceJsonRuntimeCheckTest, MixedCaseJavaRuntimeIsNormalizedAndAccepted)
{
    const std::vector<std::pair<std::string, std::string>> cases = {
        { "JAVA17", JAVA17_RUNTIME_VERSION },
        { "Java21", JAVA21_RUNTIME_VERSION }
    };
    for (const auto &item : cases) {
        nlohmann::json function = {
            {"timeout", "900"},
            {"cpu", "500"},
            {"memory", "500"},
            {"runtime", item.first}
        };
        nlohmann::json service = {
            {"service", "defaultservice"},
            {"kind", FAAS},
            {"functions", {{"javafunc", function}}}
        };

        auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

        ASSERT_TRUE(serviceInfos.IsSome()) << "runtime: " << item.first;
        ASSERT_EQ(serviceInfos.Get().size(), 1U);
        EXPECT_EQ(serviceInfos.Get()[0].functions.at("javafunc").runtime, item.second);
    }
}

TEST(ServiceJsonRuntimeCheckTest, CheckHookHandlerRegularizationSupportsJava17AndJava21)
{
    const std::vector<std::string> runtimes = { JAVA11_RUNTIME_VERSION, JAVA17_RUNTIME_VERSION,
                                                JAVA21_RUNTIME_VERSION };
    for (const auto &runtime : runtimes) {
        EXPECT_TRUE(CheckHookHandlerRegularization("org.yuanrong.handler.CallHandler", runtime))
            << "runtime: " << runtime;
        EXPECT_TRUE(CheckHookHandlerRegularization("com.example.Handler::handle", runtime))
            << "runtime: " << runtime;
        EXPECT_TRUE(CheckHookHandlerRegularization("Handler", runtime)) << "runtime: " << runtime;
        EXPECT_FALSE(CheckHookHandlerRegularization("my-handler.call", runtime)) << "runtime: " << runtime;
        EXPECT_FALSE(CheckHookHandlerRegularization("com.example.", runtime)) << "runtime: " << runtime;
        EXPECT_FALSE(CheckHookHandlerRegularization("com.example.1Handler", runtime)) << "runtime: " << runtime;
        EXPECT_FALSE(CheckHookHandlerRegularization("com." + std::string(25, 'a'), runtime))
            << "runtime: " << runtime;
        EXPECT_FALSE(CheckHookHandlerRegularization(std::string(JAVA_HANDLER_MAX_LENGTH + 1, 'a'), runtime))
            << "runtime: " << runtime;
    }
    EXPECT_FALSE(CheckHookHandlerRegularization("com.example.CallHandler", "java22"));
}

TEST(ServiceJsonRuntimeCheckTest, CheckHookHandlerAcceptsJava17AndJava21)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        FunctionHookHandlerConfig config;
        config.callHandler = "com.example.CallHandler";
        config.initHandler = "com.example.InitHandler";
        EXPECT_TRUE(CheckHookHandler(config, runtime)) << "runtime: " << runtime;

        FunctionHookHandlerConfig invalidConfig;
        invalidConfig.callHandler = "com.example.";
        EXPECT_FALSE(CheckHookHandler(invalidConfig, runtime)) << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, CheckFunctionConfigWithHookHandlerAcceptsJava17AndJava21)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        FunctionConfig config;
        config.runtime = runtime;
        config.cpu = 500;
        config.memory = 500;
        config.handler = "handler.myhandler";
        config.functionHookHandlerConfig.initHandler = "com.example.InitHandler";
        config.functionHookHandlerConfig.callHandler = "com.example.CallHandler";
        EXPECT_TRUE(CheckFunctionConfig(config)) << "runtime: " << runtime;
        EXPECT_TRUE(CheckFunction("javafunc", config)) << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, ServiceWithExplicitHookHandlerAcceptsJava17AndJava21)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        nlohmann::json function = {
            {"timeout", "900"},
            {"cpu", "500"},
            {"memory", "500"},
            {"runtime", runtime},
            {"initHandler", "com.example.InitHandler"},
            {"callHandler", "com.example.CallHandler"}
        };
        nlohmann::json service = {
            {"service", "defaultservice"},
            {"kind", YR_LIB},
            {"functions", {{"javafunc", function}}}
        };

        auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

        ASSERT_TRUE(serviceInfos.IsSome()) << "runtime: " << runtime;
        ASSERT_EQ(serviceInfos.Get().size(), 1U);
        const auto &parsed = serviceInfos.Get()[0].functions.at("javafunc");
        EXPECT_EQ(parsed.runtime, runtime);
        EXPECT_EQ(parsed.functionHookHandlerConfig.initHandler, "com.example.InitHandler");
        EXPECT_EQ(parsed.functionHookHandlerConfig.callHandler, "com.example.CallHandler");
    }
}

TEST(ServiceJsonRuntimeCheckTest, ServiceWithInvalidHookHandlerForJava21IsRejected)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", JAVA21_RUNTIME_VERSION},
        {"callHandler", "com.example."}
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", YR_LIB},
        {"functions", {{"javafunc", function}}}
    };

    EXPECT_TRUE(GetServiceInfosFromJson(nlohmann::json::array({service}).dump()).IsNone());
}

TEST(ServiceJsonRuntimeCheckTest, CheckHookHandlerRequiresCheckpointAndRecoverTogether)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        FunctionHookHandlerConfig both;
        both.checkpointHandler = "com.example.CheckpointHandler";
        both.recoverHandler = "com.example.RecoverHandler";
        EXPECT_TRUE(CheckHookHandler(both, runtime)) << "runtime: " << runtime;

        FunctionHookHandlerConfig checkpointOnly;
        checkpointOnly.checkpointHandler = "com.example.CheckpointHandler";
        EXPECT_FALSE(CheckHookHandler(checkpointOnly, runtime)) << "runtime: " << runtime;

        FunctionHookHandlerConfig recoverOnly;
        recoverOnly.recoverHandler = "com.example.RecoverHandler";
        EXPECT_FALSE(CheckHookHandler(recoverOnly, runtime)) << "runtime: " << runtime;

        FunctionHookHandlerConfig neither;
        neither.callHandler = "com.example.CallHandler";
        EXPECT_TRUE(CheckHookHandler(neither, runtime)) << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, CheckHookHandlerRejectsMismatchedCheckpointAndRecoverForJava17)
{
    nlohmann::json checkpointOnly = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", JAVA17_RUNTIME_VERSION},
        {"checkpointHandler", "com.example.CheckpointHandler"}
    };
    nlohmann::json invalidService = {
        {"service", "defaultservice"},
        {"kind", YR_LIB},
        {"functions", {{"javafunc", checkpointOnly}}}
    };
    EXPECT_TRUE(GetServiceInfosFromJson(nlohmann::json::array({invalidService}).dump()).IsNone());

    nlohmann::json both = checkpointOnly;
    both["recoverHandler"] = "com.example.RecoverHandler";
    nlohmann::json validService = {
        {"service", "defaultservice"},
        {"kind", YR_LIB},
        {"functions", {{"javafunc", both}}}
    };
    EXPECT_TRUE(GetServiceInfosFromJson(nlohmann::json::array({validService}).dump()).IsSome());
}

TEST(ServiceJsonRuntimeCheckTest, Java17AndJava21UseJavaDefaultHookHandler)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        auto builder = GetBuilder(YR_LIB, runtime);
        ASSERT_NE(builder, nullptr) << "runtime: " << runtime;
        FunctionConfig config;
        config.runtime = runtime;
        auto hookHandler = builder->HookHandler(config);
        ASSERT_EQ(hookHandler.size(), 6U) << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(INIT_HANDLER), "org.yuanrong.handler.InitHandler") << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(CALL_HANDLER), "org.yuanrong.handler.CallHandler") << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(CHECK_POINT_HANDLER), "org.yuanrong.handler.CheckPointHandler")
            << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(RECOVER_HANDLER), "org.yuanrong.handler.RecoverHandler") << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(SHUTDOWN_HANDLER), "org.yuanrong.handler.ShutdownHandler") << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(SIGNAL_HANDLER), "org.yuanrong.handler.SignalHandler") << "runtime: " << runtime;
    }
}

TEST(ServiceJsonRuntimeCheckTest, ServiceDefaultHookHandlerForJava17AndJava21UsesJavaHandlers)
{
    for (const auto &runtime : { JAVA17_RUNTIME_VERSION, JAVA21_RUNTIME_VERSION }) {
        nlohmann::json function = {
            {"timeout", "900"},
            {"cpu", "500"},
            {"memory", "500"},
            {"runtime", runtime}
        };
        nlohmann::json service = {
            {"service", "defaultservice"},
            {"kind", YR_LIB},
            {"functions", {{"javafunc", function}}}
        };
        auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());
        ASSERT_TRUE(serviceInfos.IsSome()) << "runtime: " << runtime;
        auto metas = ConvertFunctionMeta(serviceInfos.Get(), "/home/sn");
        ASSERT_TRUE(metas.IsSome()) << "runtime: " << runtime;
        ASSERT_EQ(metas.Get().size(), 1U);
        const auto &hookHandler = metas.Get()[0].funcMetaData.hookHandler;
        ASSERT_EQ(hookHandler.size(), 6U) << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(INIT_HANDLER), "org.yuanrong.handler.InitHandler") << "runtime: " << runtime;
        EXPECT_EQ(hookHandler.at(CALL_HANDLER), "org.yuanrong.handler.CallHandler") << "runtime: " << runtime;
    }
}

TEST(ServiceJsonKindTest, ActorKindIsAcceptedAndBehavesLikeYrlib)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", PYTHON_RUNTIME_VERSION}
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", ACTOR},
        {"functions", {{"actorfunc", function}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

    ASSERT_TRUE(serviceInfos.IsSome());
    ASSERT_EQ(serviceInfos.Get().size(), 1U);
    EXPECT_EQ(serviceInfos.Get()[0].kind, ACTOR);

    auto actorBuilder = std::dynamic_pointer_cast<ActorBuilder>(GetBuilder(ACTOR, PYTHON_RUNTIME_VERSION));
    auto legacyActorBuilder = std::dynamic_pointer_cast<ActorBuilder>(GetBuilder(YR_LIB, PYTHON_RUNTIME_VERSION));
    ASSERT_NE(actorBuilder, nullptr);
    ASSERT_NE(legacyActorBuilder, nullptr);
    EXPECT_EQ(actorBuilder->Handler(), legacyActorBuilder->Handler());

    FunctionConfig functionConfig;
    functionConfig.runtime = PYTHON_RUNTIME_VERSION;
    functionConfig.functionHookHandlerConfig.callHandler = "custom_call";
    EXPECT_EQ(actorBuilder->HookHandler(functionConfig), legacyActorBuilder->HookHandler(functionConfig));
    EXPECT_EQ(actorBuilder->ExtendedHandler(functionConfig), legacyActorBuilder->ExtendedHandler(functionConfig));
    EXPECT_EQ(actorBuilder->ExtendedTimeout(functionConfig), legacyActorBuilder->ExtendedTimeout(functionConfig));
}

TEST(ServiceJsonKindTest, CheckKindAcceptsActorAndLegacyYrlib)
{
    EXPECT_TRUE(CheckKind(ACTOR));
    EXPECT_TRUE(CheckKind(YR_LIB));
    EXPECT_TRUE(CheckKind(FAAS));
    EXPECT_TRUE(CheckKind(CUSTOM));
    EXPECT_TRUE(CheckKind(POSIX_RUNTIME_CUSTOM));
    EXPECT_FALSE(CheckKind(""));
    EXPECT_FALSE(CheckKind("Actor"));
    EXPECT_FALSE(CheckKind("actor "));
    EXPECT_FALSE(CheckKind("unknown_kind"));
}

TEST(ServiceJsonKindTest, NormalizeKindMapsLegacyYrlibToActor)
{
    EXPECT_EQ(NormalizeKind(YR_LIB), ACTOR);
    EXPECT_EQ(NormalizeKind(ACTOR), ACTOR);
    EXPECT_EQ(NormalizeKind(FAAS), FAAS);
    EXPECT_EQ(NormalizeKind(CUSTOM), CUSTOM);
    EXPECT_EQ(NormalizeKind("unknown_kind"), "unknown_kind");
    EXPECT_EQ(NormalizeKind(""), "");
}

TEST(ServiceJsonKindTest, ActorAndLegacyYrlibBuildersAreActorBuilder)
{
    for (const auto &kind : { ACTOR, YR_LIB }) {
        auto builder = GetBuilder(kind, JAVA17_RUNTIME_VERSION);
        ASSERT_NE(builder, nullptr) << kind;
        auto actorBuilder = std::dynamic_pointer_cast<ActorBuilder>(builder);
        ASSERT_NE(actorBuilder, nullptr) << kind;
        EXPECT_EQ(actorBuilder->Handler(), "fusion_computation_handler.fusion_computation_handler") << kind;
    }
}

TEST(ServiceJsonKindTest, CheckServiceInfoAcceptsActorKind)
{
    service_json::ServiceInfo serviceInfo;
    serviceInfo.service = "defaultservice";
    serviceInfo.kind = ACTOR;
    EXPECT_TRUE(CheckServiceInfo(serviceInfo));

    serviceInfo.service = "InvalidService";
    EXPECT_FALSE(CheckServiceInfo(serviceInfo));

    serviceInfo.service = "defaultservice";
    serviceInfo.kind = "unknown_kind";
    EXPECT_FALSE(CheckServiceInfo(serviceInfo));
}

TEST(ServiceJsonKindTest, GetBuilderReturnsNullForUnsupportedKind)
{
    EXPECT_TRUE(GetBuilder("", PYTHON_RUNTIME_VERSION) == nullptr);
    EXPECT_TRUE(GetBuilder("unknown_kind", PYTHON_RUNTIME_VERSION) == nullptr);
    EXPECT_TRUE(GetBuilder("Actor", PYTHON_RUNTIME_VERSION) == nullptr);
    EXPECT_TRUE(GetBuilder("ACTOR", PYTHON_RUNTIME_VERSION) == nullptr);
}

TEST(ServiceJsonKindTest, ActorKindMatchesYrlibForAllRuntimes)
{
    const std::vector<std::string> runtimes = {
        CPP_RUNTIME_VERSION,      JAVA_RUNTIME_VERSION,     JAVA11_RUNTIME_VERSION,
        PYTHON_RUNTIME_VERSION,   PYTHON38_RUNTIME_VERSION, PYTHON311_RUNTIME_VERSION,
        GO_RUNTIME_VERSION,       RUST_RUNTIME_VERSION
    };
    for (const auto &runtime : runtimes) {
        auto actorBuilder = std::dynamic_pointer_cast<ActorBuilder>(GetBuilder(ACTOR, runtime));
        auto legacyActorBuilder = std::dynamic_pointer_cast<ActorBuilder>(GetBuilder(YR_LIB, runtime));
        ASSERT_NE(actorBuilder, nullptr) << runtime;
        ASSERT_NE(legacyActorBuilder, nullptr) << runtime;
        EXPECT_EQ(actorBuilder->Handler(), legacyActorBuilder->Handler()) << runtime;

        FunctionConfig defaultConfig;
        defaultConfig.runtime = runtime;
        EXPECT_EQ(actorBuilder->HookHandler(defaultConfig), legacyActorBuilder->HookHandler(defaultConfig))
            << runtime;
        EXPECT_EQ(actorBuilder->ExtendedHandler(defaultConfig), legacyActorBuilder->ExtendedHandler(defaultConfig))
            << runtime;
        EXPECT_EQ(actorBuilder->ExtendedTimeout(defaultConfig), legacyActorBuilder->ExtendedTimeout(defaultConfig))
            << runtime;

        FunctionConfig customConfig;
        customConfig.runtime = runtime;
        customConfig.functionHookHandlerConfig.initHandler = "custom.init";
        customConfig.functionHookHandlerConfig.callHandler = "custom.call";
        customConfig.functionHookHandlerConfig.checkpointHandler = "custom.checkpoint";
        customConfig.functionHookHandlerConfig.recoverHandler = "custom.recover";
        customConfig.functionHookHandlerConfig.shutdownHandler = "custom.shutdown";
        customConfig.functionHookHandlerConfig.signalHandler = "custom.signal";
        customConfig.functionHookHandlerConfig.healthHandler = "custom.health";
        EXPECT_EQ(actorBuilder->HookHandler(customConfig), legacyActorBuilder->HookHandler(customConfig))
            << runtime;
    }
}

TEST(ServiceJsonKindTest, ActorBuilderHandlerAndHookHandler)
{
    auto cppBuilder = GetBuilder(ACTOR, CPP_RUNTIME_VERSION);
    ASSERT_NE(cppBuilder, nullptr);
    EXPECT_EQ(cppBuilder->Handler(), "");

    FunctionConfig cppConfig;
    cppConfig.runtime = CPP_RUNTIME_VERSION;
    EXPECT_TRUE(cppBuilder->HookHandler(cppConfig).empty());

    cppConfig.functionHookHandlerConfig.callHandler = "custom.call";
    auto cppHookHandler = cppBuilder->HookHandler(cppConfig);
    ASSERT_EQ(cppHookHandler.size(), 1U);
    EXPECT_EQ(cppHookHandler.at(CALL_HANDLER), "custom.call");

    auto pythonBuilder = GetBuilder(ACTOR, PYTHON38_RUNTIME_VERSION);
    ASSERT_NE(pythonBuilder, nullptr);
    EXPECT_EQ(pythonBuilder->Handler(), "fusion_computation_handler.fusion_computation_handler");

    FunctionConfig pythonConfig;
    pythonConfig.runtime = PYTHON38_RUNTIME_VERSION;
    auto pythonHookHandler = pythonBuilder->HookHandler(pythonConfig);
    EXPECT_EQ(pythonHookHandler.size(), 7U);
    EXPECT_EQ(pythonHookHandler.at(INIT_HANDLER), "yrlib_handler.init");
    EXPECT_EQ(pythonHookHandler.at(CALL_HANDLER), "yrlib_handler.call");
    EXPECT_EQ(pythonHookHandler.at(CHECK_POINT_HANDLER), "yrlib_handler.checkpoint");
    EXPECT_EQ(pythonHookHandler.at(RECOVER_HANDLER), "yrlib_handler.recover");
    EXPECT_EQ(pythonHookHandler.at(SHUTDOWN_HANDLER), "yrlib_handler.shutdown");
    EXPECT_EQ(pythonHookHandler.at(SIGNAL_HANDLER), "yrlib_handler.signal");
    EXPECT_EQ(pythonHookHandler.at(HEALTH_HANDLER), "yrlib_handler.health");

    pythonConfig.functionHookHandlerConfig.callHandler = "custom.call";
    auto customPythonHookHandler = pythonBuilder->HookHandler(pythonConfig);
    EXPECT_EQ(customPythonHookHandler.at(CALL_HANDLER), "custom.call");
    EXPECT_EQ(customPythonHookHandler.at(INIT_HANDLER), "yrlib_handler.init");

    auto javaBuilder = GetBuilder(ACTOR, JAVA_RUNTIME_VERSION);
    ASSERT_NE(javaBuilder, nullptr);
    EXPECT_EQ(javaBuilder->Handler(), "fusion_computation_handler.fusion_computation_handler");

    FunctionConfig javaConfig;
    javaConfig.runtime = JAVA_RUNTIME_VERSION;
    auto javaHookHandler = javaBuilder->HookHandler(javaConfig);
    EXPECT_EQ(javaHookHandler.size(), 6U);
    EXPECT_EQ(javaHookHandler.at(INIT_HANDLER), "org.yuanrong.handler.InitHandler");
    EXPECT_EQ(javaHookHandler.at(CALL_HANDLER), "org.yuanrong.handler.CallHandler");
    EXPECT_EQ(javaHookHandler.at(CHECK_POINT_HANDLER), "org.yuanrong.handler.CheckPointHandler");
    EXPECT_EQ(javaHookHandler.at(RECOVER_HANDLER), "org.yuanrong.handler.RecoverHandler");
    EXPECT_EQ(javaHookHandler.at(SHUTDOWN_HANDLER), "org.yuanrong.handler.ShutdownHandler");
    EXPECT_EQ(javaHookHandler.at(SIGNAL_HANDLER), "org.yuanrong.handler.SignalHandler");

    // Java hook handlers are fixed org.yuanrong.handler.* classes, matching Go ActorBuilder.HookHandler.
    FunctionConfig javaCustomConfig;
    javaCustomConfig.runtime = JAVA_RUNTIME_VERSION;
    javaCustomConfig.functionHookHandlerConfig.callHandler = "custom.call";
    EXPECT_EQ(javaBuilder->HookHandler(javaCustomConfig), javaHookHandler);

    auto java11Builder = GetBuilder(ACTOR, JAVA11_RUNTIME_VERSION);
    ASSERT_NE(java11Builder, nullptr);
    FunctionConfig java11Config;
    java11Config.runtime = JAVA11_RUNTIME_VERSION;
    EXPECT_EQ(java11Builder->HookHandler(java11Config), javaHookHandler);
}

TEST(ServiceJsonKindTest, ActorBuilderHasNoExtendedHandlerOrTimeout)
{
    for (const auto &runtime : { CPP_RUNTIME_VERSION, PYTHON38_RUNTIME_VERSION, JAVA_RUNTIME_VERSION }) {
        auto builder = GetBuilder(ACTOR, runtime);
        ASSERT_NE(builder, nullptr) << runtime;
        FunctionConfig config;
        config.runtime = runtime;
        EXPECT_TRUE(builder->ExtendedHandler(config).empty()) << runtime;
        EXPECT_TRUE(builder->ExtendedTimeout(config).empty()) << runtime;
    }
}

TEST(ServiceJsonKindTest, ActorAndYrlibServicesCanCoexist)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", PYTHON38_RUNTIME_VERSION}
    };
    nlohmann::json actorService = {
        {"service", "actorsvc"},
        {"kind", ACTOR},
        {"functions", {{"actorfunc", function}}}
    };
    nlohmann::json yrlibService = {
        {"service", "yrlibsvc"},
        {"kind", YR_LIB},
        {"functions", {{"yrlibfunc", function}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({actorService, yrlibService}).dump());

    ASSERT_TRUE(serviceInfos.IsSome());
    ASSERT_EQ(serviceInfos.Get().size(), 2U);
    EXPECT_EQ(serviceInfos.Get()[0].kind, ACTOR);
    EXPECT_EQ(serviceInfos.Get()[1].kind, YR_LIB);
}

TEST(ServiceJsonKindTest, ActorKindIsCaseSensitive)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", PYTHON38_RUNTIME_VERSION}
    };
    const std::vector<std::string> kinds = { "Actor", "ACTOR", "actor-kind" };
    for (const auto &kind : kinds) {
        nlohmann::json service = {
            {"service", "defaultservice"},
            {"kind", kind},
            {"functions", {{"func", function}}}
        };

        auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

        EXPECT_TRUE(serviceInfos.IsNone()) << kind;
    }
}

TEST(ServiceJsonKindTest, ActorFunctionMetaMatchesYrlibForRuntimes)
{
    const std::vector<std::string> runtimes = { CPP_RUNTIME_VERSION, PYTHON38_RUNTIME_VERSION,
                                                JAVA_RUNTIME_VERSION };
    for (const auto &runtime : runtimes) {
        nlohmann::json function = {
            {"timeout", "900"},
            {"cpu", "500"},
            {"memory", "500"},
            {"runtime", runtime},
            {"handler", "handler.myhandler"},
            {"initHandler", "custom.init"},
            {"callHandler", "custom.call"}
        };
        nlohmann::json actorService = {
            {"service", "defaultservice"},
            {"kind", ACTOR},
            {"functions", {{"actorfunc", function}}}
        };
        nlohmann::json yrlibService = {
            {"service", "defaultservice"},
            {"kind", YR_LIB},
            {"functions", {{"actorfunc", function}}}
        };

        auto actorInfos = GetServiceInfosFromJson(nlohmann::json::array({actorService}).dump());
        auto yrlibInfos = GetServiceInfosFromJson(nlohmann::json::array({yrlibService}).dump());
        ASSERT_TRUE(actorInfos.IsSome()) << runtime;
        ASSERT_TRUE(yrlibInfos.IsSome()) << runtime;

        auto actorMetas = ConvertFunctionMeta(actorInfos.Get(), "/tmp");
        auto yrlibMetas = ConvertFunctionMeta(yrlibInfos.Get(), "/tmp");
        ASSERT_TRUE(actorMetas.IsSome()) << runtime;
        ASSERT_TRUE(yrlibMetas.IsSome()) << runtime;
        ASSERT_EQ(actorMetas.Get().size(), 1U) << runtime;
        ASSERT_EQ(yrlibMetas.Get().size(), 1U) << runtime;

        const auto &actorMeta = actorMetas.Get()[0];
        const auto &yrlibMeta = yrlibMetas.Get()[0];
        EXPECT_EQ(actorMeta.funcMetaData.name, yrlibMeta.funcMetaData.name) << runtime;
        EXPECT_EQ(actorMeta.funcMetaData.urn, yrlibMeta.funcMetaData.urn) << runtime;
        EXPECT_EQ(actorMeta.funcMetaData.runtime, yrlibMeta.funcMetaData.runtime) << runtime;
        EXPECT_EQ(actorMeta.funcMetaData.handler, yrlibMeta.funcMetaData.handler) << runtime;
        EXPECT_EQ(actorMeta.funcMetaData.hookHandler, yrlibMeta.funcMetaData.hookHandler) << runtime;
        EXPECT_EQ(actorMeta.funcMetaData.version, yrlibMeta.funcMetaData.version) << runtime;
        EXPECT_EQ(actorMeta.funcMetaData.tenantId, yrlibMeta.funcMetaData.tenantId) << runtime;
        EXPECT_EQ(actorMeta.codeMetaData.deployDir, yrlibMeta.codeMetaData.deployDir) << runtime;
    }
}

TEST(ServiceJsonKindTest, UnknownKindIsStillRejected)
{
    nlohmann::json function = {
        {"timeout", "900"},
        {"cpu", "500"},
        {"memory", "500"},
        {"runtime", PYTHON_RUNTIME_VERSION}
    };
    nlohmann::json service = {
        {"service", "defaultservice"},
        {"kind", "unknown_kind"},
        {"functions", {{"func", function}}}
    };

    auto serviceInfos = GetServiceInfosFromJson(nlohmann::json::array({service}).dump());

    EXPECT_TRUE(serviceInfos.IsNone());
}

} // namespace functionsystem::test
