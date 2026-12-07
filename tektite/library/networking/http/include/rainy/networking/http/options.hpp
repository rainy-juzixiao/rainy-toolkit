/*
 * Copyright 2026 rainy-juzixiao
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
#ifndef RAINY_NETWORKING_HTTP_OPTIONS_HPP
#define RAINY_NETWORKING_HTTP_OPTIONS_HPP
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <rainy/core/text/string.hpp>

namespace rainy::networking::http {
    /** @brief Selects the acceptable HTTP version.
     *  @brief 选择可用的 HTTP 版本。
     */
    enum class protocol_policy {
        automatic,
        http_1_1_only,
        http_2_only
    };

    /** @brief Identifies a host and port.
     *  @brief 指定主机和端口。
     */
    struct address {
        core::text::string host;
        std::uint16_t port{0};
    };
}
#endif
