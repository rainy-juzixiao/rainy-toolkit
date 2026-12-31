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
#ifndef RAINY_NETWORKING_WEBSOCKET_OPTIONS_HPP
#define RAINY_NETWORKING_WEBSOCKET_OPTIONS_HPP
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/container/optional.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/options.hpp>
#include <rainy/networking/http/server.hpp>

namespace rainy::networking::websocket {
    using http::address;
    using http::client_tls_options;
    using http::server_tls_options;

    /**
     * \lang english
     * @brief Selects how WebSocket connections are established.
     *
     * @brief Automatic mode prefers HTTP/2 over TLS and uses HTTP/1.1 for cleartext.
     *
     * \lang simp-chinese
     * @brief 选择 WebSocket 的传输方式。
     *
     * @brief 自动模式在 TLS 下优先使用 HTTP/2，在明文下使用 HTTP/1.1。
     */
    enum class transport_policy {
        automatic,
        http_1_1,
        http_2
    };

    /**
     * \lang english
     * @brief Configures WebSocket client handshakes and message limits.
     *
     * @brief Subprotocol names are offered in their configured order.
     *
     * \lang simp-chinese
     * @brief 配置 WebSocket 客户端握手及消息限制。
     *
     * @brief 按配置顺序向服务端提供子协议。
     */
    struct client_options {
        core::text::string origin;
        core::text::string user_agent;
        core::collections::vector<core::text::string> subprotocols;
        /**
         * \lang english
         * @brief Limits the entire connection and upgrade attempt.
         *
         * \lang simp-chinese
         * @brief 限制建连和升级的总耗时。
         */
        std::chrono::milliseconds handshake_timeout{10000};
        /**
         * \lang english
         * @brief Limits each ordinary send or receive operation.
         *
         * \lang simp-chinese
         * @brief 限制每次普通发送或接收操作的耗时。
         */
        std::chrono::milliseconds idle_timeout{30000};
        /**
         * \lang english
         * @brief Caps the size of a complete message, including fragmented messages.
         *
         * \lang simp-chinese
         * @brief 限制完整消息的大小，包括分片消息。
         */
        std::size_t max_message_size{16u * 1024u * 1024u};
        client_tls_options tls{};
        /**
         * \lang english
         * @brief Supplies the complete Authorization field value for the upgrade request.
         *
         * \lang simp-chinese
         * @brief 指定升级请求的完整 Authorization 字段值。
         */
        core::text::string authorization;
        /**
         * \lang english
         * @brief Selects the client transport policy.
         *
         * @brief An explicit HTTP/2 policy requires TLS and peer support.
         *
         * \lang simp-chinese
         * @brief 设置客户端传输策略。
         *
         * @brief 明确选择 HTTP/2 时必须使用 TLS，且对端必须支持。
         */
        transport_policy transport{transport_policy::automatic};
        /**
         * \lang english
         * @brief Offers the RFC 7692 permessage-deflate extension when optional compression support is available.
         *
         * @brief The implementation negotiates client and server no-context-takeover with default window bits only.
         *
         * \lang simp-chinese
         * @brief 存在可选压缩支持时，提供 RFC 7692 permessage-deflate 扩展。
         *
         * @brief 实现仅协商双方 no-context-takeover 且使用默认 window bits。
         */
        bool enable_permessage_deflate{false};
    };

    /**
     * \lang english
     * @brief Configures the WebSocket listener and its connections.
     *
     * @brief Port zero requests an available port from the operating system.
     *
     * \lang simp-chinese
     * @brief 配置 WebSocket 监听及连接。
     *
     * @brief 端口为零时，由操作系统分配可用端口。
     */
    struct server_options {
        core::text::string host;
        std::uint16_t port{0};
        /**
         * \lang english
         * @brief Orders acceptable subprotocols by server preference.
         *
         * \lang simp-chinese
         * @brief 按服务端优先级排列可接受的子协议。
         */
        core::collections::vector<core::text::string> subprotocols;
        std::chrono::milliseconds idle_timeout{30000};
        /**
         * \lang english
         * @brief Bounds the network grace period on shutdown.
         *
         * \lang simp-chinese
         * @brief 限制停机时网络操作的宽限期。
         */
        std::chrono::milliseconds shutdown_timeout{5000};
        std::size_t max_message_size{16u * 1024u * 1024u};
        /**
         * \lang english
         * @brief Enables secure WebSocket connections when configured.
         *
         * \lang simp-chinese
         * @brief 配置后启用安全 WebSocket 连接。
         */
        core::container::optional<server_tls_options> tls{};
        /**
         * \lang english
         * @brief Selects the server transport policy.
         *
         * @brief HTTP/2 is available on TLS listeners.
         *
         * \lang simp-chinese
         * @brief 设置服务端传输策略。
         *
         * @brief HTTP/2 适用于 TLS 监听器。
         */
        transport_policy transport{transport_policy::automatic};
        /**
         * \lang english
         * @brief Accepts the RFC 7692 permessage-deflate extension when optional compression support is available.
         *
         * @brief The implementation negotiates client and server no-context-takeover with default window bits only.
         *
         * \lang simp-chinese
         * @brief 存在可选压缩支持时，接受 RFC 7692 permessage-deflate 扩展。
         *
         * @brief 实现仅协商双方 no-context-takeover 且使用默认 window bits。
         */
        bool enable_permessage_deflate{false};
    };
}
#endif
