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
#ifndef RAINY_NETWORKING_WEBSOCKET_CLIENT_HPP
#define RAINY_NETWORKING_WEBSOCKET_CLIENT_HPP
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/networking/websocket/frame.hpp>
#include <rainy/networking/websocket/options.hpp>
#include <rainy/networking/websocket/result.hpp>

namespace rainy::networking::websocket {
    /**
     * \lang english
     * @brief Owns one client WebSocket connection at a time.
     *
     * @brief Each operation is synchronous. A closed client can connect again.
     *
     * \lang simp-chinese
     * @brief 每次拥有一条客户端 WebSocket 连接。
     *
     * @brief 操作以同步方式完成。连接关闭后可重新连接。
     */
    class RAINY_TOOLKIT_API client {
    public:
        /**
         * \lang english
         * @brief Creates a client using the supplied options.
         *
         * \lang simp-chinese
         * @brief 使用给定选项创建客户端。
         */
        explicit client(client_options options = client_options{});

        /**
         * \lang english
         * @brief Releases the client connection.
         *
         * \lang simp-chinese
         * @brief 释放客户端连接。
         */
        ~client();

        /**
         * \lang english
         * @brief Transfers ownership of a client connection.
         *
         * \lang simp-chinese
         * @brief 转移客户端连接的所有权。
         */
        client(client &&right) noexcept;

        /**
         * \lang english
         * @brief Replaces the connection with one moved from another client.
         *
         * \lang simp-chinese
         * @brief 以另一客户端转移的连接替换当前连接。
         */
        client &operator=(client &&right) noexcept;
        client(const client &) = delete;
        client &operator=(const client &) = delete;

        /**
         * \lang english
         * @brief Connects to an absolute ws or wss URL.
         *
         * \lang simp-chinese
         * @brief 连接到绝对 ws 或 wss URL。
         */
        result connect(core::text::string_view url);

        /**
         * \lang english
         * @brief Returns the last upgrade response status, or zero if none was parsed.
         *
         * \lang simp-chinese
         * @brief 返回最近一次升级响应的状态码，未解析到响应时返回零。
         */
        RAINY_NODISCARD std::uint16_t handshake_status() const noexcept;

        /**
         * \lang english
         * @brief Sends one complete text or binary message.
         *
         * \lang simp-chinese
         * @brief 发送一条完整的文本或二进制消息。
         */
        result send(message_type type, core::text::string_view payload);

        /**
         * \lang english
         * @brief Receives a complete message and handles control traffic automatically.
         *
         * \lang simp-chinese
         * @brief 接收完整消息并自动处理控制消息。
         */
        result receive(message &out);

        /**
         * \lang english
         * @brief Sends a ping with up to 125 bytes of payload.
         *
         * \lang simp-chinese
         * @brief 发送有效载荷不超过 125 字节的 ping。
         */
        result ping(core::text::string_view payload = {});

        /**
         * \lang english
         * @brief Closes the connection with the supplied reason and status.
         *
         * \lang simp-chinese
         * @brief 使用给定状态码和原因关闭连接。
         */
        result close(close_code code = close_code::normal, core::text::string_view reason = {});

        /**
         * \lang english
         * @brief Reports whether the upgraded connection is open.
         *
         * \lang simp-chinese
         * @brief 判断升级后的连接是否仍然打开。
         */
        RAINY_NODISCARD bool is_open() const noexcept;

        /**
         * \lang english
         * @brief Returns the negotiated subprotocol or an empty view.
         *
         * \lang simp-chinese
         * @brief 返回协商得到的子协议，未协商时返回空视图。
         */
        RAINY_NODISCARD core::text::string_view subprotocol() const noexcept;

        /**
         * \lang english
         * @brief Reports the negotiated transport.
         *
         * @brief Returns automatic when the connection is closed.
         *
         * \lang simp-chinese
         * @brief 返回已协商的传输方式。
         *
         * @brief 连接关闭时返回 automatic。
         */
        RAINY_NODISCARD transport_policy negotiated_transport() const noexcept;

        /**
         * \lang english
         * @brief Returns true when the open connection negotiated permessage-deflate.
         *
         * \lang simp-chinese
         * @brief 当前打开的连接已协商 permessage-deflate 时返回 true。
         */
        RAINY_NODISCARD rain_fn negotiated_permessage_deflate() const noexcept -> bool;

    private:
        friend class async_client;
        struct state;
        rain_fn poll(message &out, bool &received, core::text::string &pong, std::chrono::milliseconds budget) -> std::error_code;
        rain_fn abort_session() -> void;
        core::memory::nebula_ptr<state> state_;
    };
}
#endif
