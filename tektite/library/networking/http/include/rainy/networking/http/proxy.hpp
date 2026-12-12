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
#ifndef RAINY_NETWORKING_HTTP_PROXY_HPP
#define RAINY_NETWORKING_HTTP_PROXY_HPP

#include <cstdint>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/text/string.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Selects the proxy protocol used to reach an origin.
     *
     * \lang simp-chinese
     * @brief 选择访问源站时使用的代理协议。
     */
    enum class proxy_kind {
        /**
         * \lang english
         * @brief Uses an HTTP proxy.
         *
         * \lang simp-chinese
         * @brief 使用 HTTP 代理。
         */
        http,
        /**
         * \lang english
         * @brief Uses a SOCKS5 proxy.
         *
         * \lang simp-chinese
         * @brief 使用 SOCKS5 代理。
         */
        socks5
    };

    /**
     * \lang english
     * @brief Configures a proxy and its bypass rules.
     *
     * @brief Credentials are sent only to the proxy. An explicit host takes precedence over environment settings.
     *
     * \lang simp-chinese
     * @brief 配置代理及其绕过规则。
     *
     * @brief 凭据只发送给代理。显式配置的主机优先于环境变量。
     */
    struct proxy_options {
        /**
         * \lang english
         * @brief Selects the proxy protocol.
         *
         * \lang simp-chinese
         * @brief 选择代理协议。
         */
        proxy_kind kind{proxy_kind::http};
        /**
         * \lang english
         * @brief Specifies the proxy host.
         *
         * \lang simp-chinese
         * @brief 设置代理主机。
         */
        core::text::string host;
        /**
         * \lang english
         * @brief Specifies the proxy port. Zero uses the protocol default.
         *
         * \lang simp-chinese
         * @brief 设置代理端口。零使用协议默认端口。
         */
        std::uint16_t port{0};
        /**
         * \lang english
         * @brief Specifies the username sent to the proxy.
         *
         * \lang simp-chinese
         * @brief 设置向代理发送的用户名。
         */
        core::text::string username;
        /**
         * \lang english
         * @brief Specifies the password sent to the proxy.
         *
         * \lang simp-chinese
         * @brief 设置向代理发送的密码。
         */
        core::text::string password;
        /**
         * \lang english
         * @brief Uses an end-to-end connection for cleartext HTTP origins.
         *
         * \lang simp-chinese
         * @brief 为明文 HTTP 源站建立端到端连接。
         */
        bool force_tunnel{false};
        /**
         * \lang english
         * @brief Reads proxy settings and bypass rules at construction.
         *
         * @brief Reads HTTP_PROXY, HTTPS_PROXY, ALL_PROXY, and NO_PROXY once.
         *
         * \lang simp-chinese
         * @brief 构造客户端时读取环境中的代理和绕过规则。
         *
         * @brief 只读取一次 HTTP_PROXY、HTTPS_PROXY、ALL_PROXY 和 NO_PROXY。
         */
        bool use_environment{false};
        /**
         * \lang english
         * @brief Lists host names, dotted suffixes, or "*" that bypass the proxy.
         *
         * @brief Rules may specify a port and are combined with enabled environment rules.
         *
         * \lang simp-chinese
         * @brief 列出绕过代理的主机名、点后缀或 "*"。
         *
         * @brief 规则可以指定端口。启用环境配置时，合并两处绕过规则。
         */
        core::collections::vector<core::text::string> no_proxy;
    };
}
#endif
