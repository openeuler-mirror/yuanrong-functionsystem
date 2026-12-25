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

#include "common/yaml_tool/yaml_tool.h"

#include <gtest/gtest.h>
#include <map>

#include "common/service_json/service_json.h"

namespace functionsystem::test {

const std::string yamlStr1 =
    "- service: oxx\n"
    "  kind: yrlib\n"
    "  description: this is oxx demo\n"
    "  functions:\n"
    "    oxx:\n"
    "      timeout: 86400\n"
    "      cpu: 1500\n"
    "      memory: 3000\n"
    "      runtime: cpp11\n"
    "      concurrentNum: 20\n"
    "      environment:\n"
    "        key: value\n"
    "      storageType: local\n"
    "      codePath: /tmp/home/sn/";

const std::string yamlStr2 =
    "- service: wm\n"
    "  kind: yrlib\n"
    "  description: this is wm demo\n"
    "  functions:\n"
    "    wm:\n"
    "      timeout: 86400\n"
    "      cpu: 1500\n"
    "      memory: 3000\n"
    "      runtime: cpp11\n"
    "      concurrentNum: 20\n"
    "      environment:\n"
    "        WEIMING_HOME: /data/build/centos7.x86_64.release\n"
    "      storageType: local\n"
    "      codePath: /data/build/centos7.x86_64.release/lib/pkg";

const std::string yamlStrActor1 =
    "- service: oxx\n"
    "  kind: actor\n"
    "  description: this is oxx demo\n"
    "  functions:\n"
    "    oxx:\n"
    "      timeout: 86400\n"
    "      cpu: 1500\n"
    "      memory: 3000\n"
    "      runtime: cpp11\n"
    "      concurrentNum: 20\n"
    "      environment:\n"
    "        key: value\n"
    "      storageType: local\n"
    "      codePath: /tmp/home/sn/";

const std::string yamlStrActor2 =
    "- service: wm\n"
    "  kind: actor\n"
    "  description: this is wm demo\n"
    "  functions:\n"
    "    wm:\n"
    "      timeout: 86400\n"
    "      cpu: 1500\n"
    "      memory: 3000\n"
    "      runtime: cpp11\n"
    "      concurrentNum: 20\n"
    "      environment:\n"
    "        WEIMING_HOME: /data/build/centos7.x86_64.release\n"
    "      storageType: local\n"
    "      codePath: /data/build/centos7.x86_64.release/lib/pkg";

const std::string yamlStrActorMulti =
    "- service: actorapp\n"
    "  kind: actor\n"
    "  description: multi function actor demo\n"
    "  functions:\n"
    "    pyactor:\n"
    "      timeout: 900\n"
    "      cpu: 500\n"
    "      memory: 500\n"
    "      runtime: python3.8\n"
    "      environment:\n"
    "        KEY1: VALUE1\n"
    "      storageType: local\n"
    "      codePath: /tmp/home/sn/\n"
    "    javaactor:\n"
    "      timeout: 900\n"
    "      cpu: 500\n"
    "      memory: 500\n"
    "      runtime: java1.8\n"
    "      storageType: local\n"
    "      codePath: /tmp/home/sn/";

class YamlToolTest : public ::testing::Test {};

std::string PrintHookHandler(std::map<std::string, std::string> hookHandler)
{
    std::string str = "{";
    for (auto &handler : hookHandler) {
        str += "[" + handler.first + " : " + handler.second + "]";
    }
    str += "}";
    return str;
}

TEST_F(YamlToolTest, TranslateSuccess)
{
    std::string expectJsonStr =
        "[{\"service\": \"oxx\", \"kind\": \"yrlib\", \"description\": \"this is oxx demo\", \"functions\": {\"oxx\": "
        "{\"timeout\": \"86400\", \"cpu\": \"1500\", \"memory\": \"3000\", \"runtime\": \"cpp11\", \"concurrentNum\": "
        "\"20\", \"environment\": {\"key\": \"value\"}, \"storageType\": \"local\", \"codePath\": \"/tmp/home/sn/\"}}}]";

    auto jsonStr = std::string(YamlToJson(yamlStr1));

    EXPECT_STREQ(jsonStr.c_str(), expectJsonStr.c_str());
}

TEST_F(YamlToolTest, TranslateActorKindSuccess)
{
    std::string expectJsonStr =
        "[{\"service\": \"oxx\", \"kind\": \"actor\", \"description\": \"this is oxx demo\", \"functions\": {\"oxx\": "
        "{\"timeout\": \"86400\", \"cpu\": \"1500\", \"memory\": \"3000\", \"runtime\": \"cpp11\", \"concurrentNum\": "
        "\"20\", \"environment\": {\"key\": \"value\"}, \"storageType\": \"local\", "
        "\"codePath\": \"/tmp/home/sn/\"}}}]";

    auto jsonStr = std::string(YamlToJson(yamlStrActor1));

    EXPECT_STREQ(jsonStr.c_str(), expectJsonStr.c_str());
}

TEST_F(YamlToolTest, TranslateActorKindWithMultipleFunctions)
{
    auto jsonStr = std::string(YamlToJson(yamlStrActorMulti));
    auto parsed = nlohmann::json::parse(jsonStr);

    ASSERT_EQ(parsed.size(), 1U);
    EXPECT_EQ(parsed[0]["service"], "actorapp");
    EXPECT_EQ(parsed[0]["kind"], "actor");
    ASSERT_EQ(parsed[0]["functions"].size(), 2U);
    EXPECT_EQ(parsed[0]["functions"]["pyactor"]["runtime"], "python3.8");
    EXPECT_EQ(parsed[0]["functions"]["pyactor"]["environment"]["KEY1"], "VALUE1");
    EXPECT_EQ(parsed[0]["functions"]["javaactor"]["runtime"], "java1.8");
}

TEST_F(YamlToolTest, GetFunctionMetaSuccess)
{
    auto jsonStr = std::string(YamlToJson(yamlStr2.c_str()));

    auto serviceInfosOpt = service_json::GetServiceInfosFromJson(jsonStr);
    ASSERT_TRUE(serviceInfosOpt.IsSome());
    EXPECT_EQ(serviceInfosOpt.Get().size(), size_t{1});

    auto functionMetas = service_json::ConvertFunctionMeta(serviceInfosOpt.Get(), "/home/sn");

    ASSERT_TRUE(functionMetas.IsSome());
    EXPECT_EQ(functionMetas.Get().size(), size_t{1});

    for (auto functionMeta : functionMetas.Get()) {
        YRLOG_INFO("name: {}", functionMeta.funcMetaData.name);
        YRLOG_INFO("urn: {}", functionMeta.funcMetaData.urn);
        YRLOG_INFO("runtime: {}", functionMeta.funcMetaData.runtime);
        YRLOG_INFO("handler: {}", functionMeta.funcMetaData.handler);
        YRLOG_INFO("codeSha256: {}", functionMeta.funcMetaData.codeSha256);
        YRLOG_INFO("entryFile: {}", functionMeta.funcMetaData.entryFile);
        YRLOG_INFO("hookHandler: {}", PrintHookHandler(functionMeta.funcMetaData.hookHandler));
        YRLOG_INFO("version: {}", functionMeta.funcMetaData.version);
        YRLOG_INFO("tenantID: {}", functionMeta.funcMetaData.tenantId);
        YRLOG_INFO("storage: {}", functionMeta.codeMetaData.storageType);
        YRLOG_INFO("bucketID: {}", functionMeta.codeMetaData.bucketID);
        YRLOG_INFO("objectID: {}", functionMeta.codeMetaData.objectID);
        YRLOG_INFO("deployDir: {}", functionMeta.codeMetaData.deployDir);
        YRLOG_INFO("envKey: {}", functionMeta.envMetaData.envKey);
        YRLOG_INFO("envInfo: {}", functionMeta.envMetaData.envInfo);
        YRLOG_INFO("encryptedUserData: {}", functionMeta.envMetaData.encryptedUserData);
        YRLOG_INFO("resources: {}", functionMeta.resources.ShortDebugString());
        YRLOG_INFO("maxInstance: {}", functionMeta.extendedMetaData.instanceMetaData.maxInstance);
        YRLOG_INFO("minInstance: {}", functionMeta.extendedMetaData.instanceMetaData.minInstance);
        YRLOG_INFO("concurrentNum: {}", functionMeta.extendedMetaData.instanceMetaData.concurrentNum);
        YRLOG_INFO("cacheInstance: {}", functionMeta.extendedMetaData.instanceMetaData.cacheInstance);
    }

    sleep(1);
}

TEST_F(YamlToolTest, GetFunctionMetaSuccessWithActorKind)
{
    auto actorJsonStr = std::string(YamlToJson(yamlStrActor2.c_str()));
    auto actorServiceInfosOpt = service_json::GetServiceInfosFromJson(actorJsonStr);
    ASSERT_TRUE(actorServiceInfosOpt.IsSome());
    ASSERT_EQ(actorServiceInfosOpt.Get().size(), size_t{1});
    EXPECT_EQ(actorServiceInfosOpt.Get()[0].kind, service_json::ACTOR);

    auto actorFunctionMetas = service_json::ConvertFunctionMeta(actorServiceInfosOpt.Get(), "/home/sn");
    ASSERT_TRUE(actorFunctionMetas.IsSome());
    ASSERT_EQ(actorFunctionMetas.Get().size(), size_t{1});

    // yamlStr2 has the same content as yamlStrActor2 except kind=yrlib; both must build the same FunctionMeta
    auto yrlibJsonStr = std::string(YamlToJson(yamlStr2.c_str()));
    auto yrlibServiceInfosOpt = service_json::GetServiceInfosFromJson(yrlibJsonStr);
    ASSERT_TRUE(yrlibServiceInfosOpt.IsSome());
    ASSERT_EQ(yrlibServiceInfosOpt.Get().size(), size_t{1});
    EXPECT_EQ(yrlibServiceInfosOpt.Get()[0].kind, service_json::YR_LIB);

    auto yrlibFunctionMetas = service_json::ConvertFunctionMeta(yrlibServiceInfosOpt.Get(), "/home/sn");
    ASSERT_TRUE(yrlibFunctionMetas.IsSome());
    ASSERT_EQ(yrlibFunctionMetas.Get().size(), size_t{1});

    auto actorMeta = actorFunctionMetas.Get()[0];
    auto yrlibMeta = yrlibFunctionMetas.Get()[0];
    EXPECT_EQ(actorMeta.funcMetaData.name, yrlibMeta.funcMetaData.name);
    EXPECT_EQ(actorMeta.funcMetaData.urn, yrlibMeta.funcMetaData.urn);
    EXPECT_EQ(actorMeta.funcMetaData.runtime, yrlibMeta.funcMetaData.runtime);
    EXPECT_EQ(actorMeta.funcMetaData.handler, yrlibMeta.funcMetaData.handler);
    EXPECT_EQ(actorMeta.funcMetaData.hookHandler, yrlibMeta.funcMetaData.hookHandler);
    EXPECT_EQ(actorMeta.funcMetaData.version, yrlibMeta.funcMetaData.version);
    EXPECT_EQ(actorMeta.funcMetaData.tenantId, yrlibMeta.funcMetaData.tenantId);
    EXPECT_EQ(actorMeta.codeMetaData.deployDir, yrlibMeta.codeMetaData.deployDir);
    EXPECT_EQ(actorMeta.extendedMetaData.instanceMetaData.concurrentNum,
              yrlibMeta.extendedMetaData.instanceMetaData.concurrentNum);
    EXPECT_EQ(actorMeta.extendedMetaData.instanceMetaData.maxInstance,
              yrlibMeta.extendedMetaData.instanceMetaData.maxInstance);
}

TEST_F(YamlToolTest, GetFunctionMetaSuccessWithActorKindForMultipleRuntimes)
{
    auto jsonStr = std::string(YamlToJson(yamlStrActorMulti));
    auto serviceInfosOpt = service_json::GetServiceInfosFromJson(jsonStr);
    ASSERT_TRUE(serviceInfosOpt.IsSome());
    ASSERT_EQ(serviceInfosOpt.Get().size(), size_t{1});
    EXPECT_EQ(serviceInfosOpt.Get()[0].kind, service_json::ACTOR);

    auto functionMetas = service_json::ConvertFunctionMeta(serviceInfosOpt.Get(), "/home/sn");
    ASSERT_TRUE(functionMetas.IsSome());
    ASSERT_EQ(functionMetas.Get().size(), size_t{2});

    std::map<std::string, FunctionMeta> metaByName;
    for (const auto &meta : functionMetas.Get()) {
        metaByName.emplace(meta.funcMetaData.name, meta);
    }
    ASSERT_EQ(metaByName.count("0-actorapp-pyactor"), size_t{1});
    ASSERT_EQ(metaByName.count("0-actorapp-javaactor"), size_t{1});

    // Actor metadata always uses the actor builder handler, matching Go ActorBuilder.Handler().
    const auto &pythonMeta = metaByName.at("0-actorapp-pyactor");
    EXPECT_EQ(pythonMeta.funcMetaData.runtime, "python3.8");
    EXPECT_EQ(pythonMeta.funcMetaData.handler, "fusion_computation_handler.fusion_computation_handler");
    EXPECT_EQ(pythonMeta.funcMetaData.hookHandler.at("init"), "yrlib_handler.init");
    EXPECT_EQ(pythonMeta.funcMetaData.hookHandler.at("call"), "yrlib_handler.call");

    const auto &javaMeta = metaByName.at("0-actorapp-javaactor");
    EXPECT_EQ(javaMeta.funcMetaData.runtime, "java1.8");
    EXPECT_EQ(javaMeta.funcMetaData.handler, "fusion_computation_handler.fusion_computation_handler");
    EXPECT_EQ(javaMeta.funcMetaData.hookHandler.at("init"), "org.yuanrong.handler.InitHandler");
    EXPECT_EQ(javaMeta.funcMetaData.hookHandler.at("call"), "org.yuanrong.handler.CallHandler");
}

}  // namespace functionsystem::test
