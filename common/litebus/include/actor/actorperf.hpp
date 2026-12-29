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

#ifndef LITEBUS_ACTOR_PERF_HPP
#define LITEBUS_ACTOR_PERF_HPP

#include <cstdint>
#include <string>

namespace litebus {

class ActorPerfMonitor {
public:
    static void Enable(bool enable);
    static bool Enabled();
    static void Record(const std::string &actor, const std::string &message, uint64_t waitUs, uint64_t execUs,
                       uint64_t depth);
    static std::string DumpAndReset();
};

}  // namespace litebus

#endif  // LITEBUS_ACTOR_PERF_HPP
