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

#ifndef RAINY_HAS_COMPRESSION
#define RAINY_HAS_COMPRESSION 0
#endif

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Selects the permitted HTTP versions.
     *
     * @brief Automatic mode selects between HTTP/1.1 and HTTP/2.
     *
     * \lang simp-chinese
     * @brief 选择允许使用的 HTTP 版本。
     *
     * @brief 自动模式在 HTTP/1.1 和 HTTP/2 之间选择。
     */
    enum class protocol_policy {
        automatic,
        http_1_1_only,
        http_2_only,
        /**
         * \lang english
         * @brief Requires HTTP/3 from the optional backend.
         *
         * \lang simp-chinese
         * @brief 要求使用可选后端提供的 HTTP/3。
         */
        http_3_only
    };

    /**
     * \lang english
     * @brief Identifies an HTTP endpoint.
     *
     * @brief When binding a server, port zero requests an available port.
     *
     * \lang simp-chinese
     * @brief 标识 HTTP 端点。
     *
     * @brief 服务端绑定时，端口为零表示请求分配可用端口。
     */
    struct address {
        core::text::string host;
        std::uint16_t port{0};
    };
}
#endif
