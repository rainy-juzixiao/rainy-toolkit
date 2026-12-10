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
#ifndef RAINY_NETWORKING_WEBSOCKET_SERVER_HPP
#define RAINY_NETWORKING_WEBSOCKET_SERVER_HPP
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/networking/websocket/frame.hpp>
#include <rainy/networking/websocket/options.hpp>
#include <rainy/networking/websocket/result.hpp>

namespace rainy::networking::websocket {
    /**
     * \lang english
     * @brief Listens for and dispatches WebSocket connections.
     *
     * @brief HTTP/2 streams share the network worker of their connection.
     * Synchronous handlers for those streams can run concurrently.
     *
     * \lang simp-chinese
     * @brief 监听并分派 WebSocket 连接。
     *
     * @brief 同一 HTTP/2 连接上的各条流共享网络工作线程，其同步处理器可并发执行。
     */
    class RAINY_TOOLKIT_API server {
    public:
        /**
         * \lang english
         * @brief Provides access to one connection during its handler invocation.
         *
         * \lang simp-chinese
         * @brief 在处理器调用期间提供对一条连接的访问。
         */
        class RAINY_TOOLKIT_API connection {
        public:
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
             * @brief Returns the path from the upgrade request.
             *
             * \lang simp-chinese
             * @brief 返回升级请求中的路径。
             */
            RAINY_NODISCARD core::text::string_view path() const noexcept;

            /**
             * \lang english
             * @brief Returns the query from the upgrade request.
             *
             * \lang simp-chinese
             * @brief 返回升级请求中的查询字符串。
             */
            RAINY_NODISCARD core::text::string_view query() const noexcept;

            /**
             * \lang english
             * @brief Finds an upgrade request header by its case-insensitive name.
             *
             * \lang simp-chinese
             * @brief 按不区分大小写的名称查找升级请求头。
             */
            RAINY_NODISCARD core::text::string_view header(core::text::string_view name) const noexcept;

            connection(const connection &) = delete;
            connection &operator=(const connection &) = delete;

        private:
            friend class server;
            struct state;
            explicit connection(state &value) noexcept;
            state *state_;
        };

        /**
         * \lang english
         * @brief Handles one accepted connection and any handshake error.
         *
         * \lang simp-chinese
         * @brief 处理一条已接受的连接及其握手错误。
         */
        using handler_type = functional::move_only_delegate<void(std::error_code, connection &)>;

        /**
         * \lang english
         * @brief Creates a server using the supplied options.
         *
         * \lang simp-chinese
         * @brief 使用给定选项创建服务端。
         */
        explicit server(server_options options = server_options{});

        /**
         * \lang english
         * @brief Releases the listener and server state.
         *
         * \lang simp-chinese
         * @brief 释放监听器及服务端状态。
         */
        ~server();

        /**
         * \lang english
         * @brief Transfers ownership of a server.
         *
         * \lang simp-chinese
         * @brief 转移服务端的所有权。
         */
        server(server &&right) noexcept;

        /**
         * \lang english
         * @brief Replaces the state with one moved from another server.
         *
         * \lang simp-chinese
         * @brief 以另一服务端转移的状态替换当前状态。
         */
        server &operator=(server &&right) noexcept;
        server(const server &) = delete;
        server &operator=(const server &) = delete;

        /**
         * \lang english
         * @brief Binds the listener and dispatches accepted connections.
         *
         * \lang simp-chinese
         * @brief 绑定监听地址并分派已接受的连接。
         */
        std::error_code listen_and_serve(handler_type handler);

        /**
         * \lang english
         * @brief Binds the configured address and obtains a port if it is zero.
         *
         * \lang simp-chinese
         * @brief 绑定配置的地址，端口为零时分配可用端口。
         */
        std::error_code bind();

        /**
         * \lang english
         * @brief Returns the address of the bound listener.
         *
         * \lang simp-chinese
         * @brief 返回监听器绑定后的地址。
         */
        RAINY_NODISCARD address local_address() const noexcept;

        /**
         * \lang english
         * @brief Serves the bound listener until stopped or a listener error occurs.
         *
         * @brief During shutdown, connections are interrupted after the network grace period.
         * The function returns after all synchronous handlers and their workers finish.
         *
         * \lang simp-chinese
         * @brief 在已绑定的监听器上提供服务，直到停止或监听器出错。
         *
         * @brief 停机宽限期耗尽时会中断连接。同步处理器和工作线程退出后，函数才会返回。
         */
        std::error_code serve(handler_type handler);

        /**
         * \lang english
         * @brief Stops acceptance and starts the connection shutdown period.
         *
         * \lang simp-chinese
         * @brief 停止接受新连接并启动连接关闭流程。
         */
        void stop() noexcept;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
    };
}
#endif
