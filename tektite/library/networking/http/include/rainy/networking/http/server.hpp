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
#ifndef RAINY_NETWORKING_HTTP_SERVER_HPP
#define RAINY_NETWORKING_HTTP_SERVER_HPP
#include <rainy/core/functional/delegate.hpp>
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/networking/http/options.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/response.hpp>
#include <system_error>

namespace rainy::networking::http {
    /** @brief Configures the server certificate and client verification.
     *  @brief 配置服务端证书和客户端验证。
     */
    struct server_tls_options {
        core::text::string certificate_chain_file;
        core::text::string private_key_file;
        core::text::string ca_file;
        bool require_client_certificate{false};
    };

    /** @brief Configures server limits and security.
     *  @brief 配置服务端的限制和安全选项。
     */
    struct server_options {
        protocol_policy protocol{protocol_policy::automatic};
        core::container::optional<server_tls_options> tls{};
        std::chrono::milliseconds request_timeout{30000};
        std::chrono::milliseconds idle_timeout{60000};
        std::chrono::milliseconds shutdown_timeout{5000};
        std::size_t max_request_header_size{64u * 1024u};
        std::size_t max_request_body_size{16u * 1024u * 1024u};
    };

    /** @brief Owns the HTTP server and its handlers.
     *  @brief 持有 HTTP 服务端及其处理器。
     */
    class RAINY_TOOLKIT_API server {
    public:
        /** @brief Handles a request and returns a response. Handlers may run concurrently.
         *  @brief 处理请求并返回响应。处理器可能并发执行。
         */
        using handler_type = functional::move_only_delegate<response(const request &)>;
        /** @brief Creates a server with the supplied options.
         *  @brief 使用指定选项创建服务端。
         */
        explicit server(server_options options = server_options{});
        /** @brief Releases server resources.
         *  @brief 释放服务端资源。
         */
        ~server();
        /** @brief Transfers ownership of the server state.
         *  @brief 转移服务端状态的所有权。
         */
        server(server &&right) noexcept;
        server &operator=(server &&right) noexcept;

        server(const server &) = delete;
        server &operator=(const server &) = delete;

        /** @brief Registers a handler for a method and path pattern.
         *  @brief 注册指定方法和路径模式的处理器。
         */
        server &route(core::text::string_view method, core::text::string_view pattern, handler_type handler);
        /** @brief Registers a GET handler.
         *  @brief 注册 GET 处理器。
         */
        server &get(core::text::string_view pattern, handler_type handler);
        /** @brief Registers a HEAD handler.
         *  @brief 注册 HEAD 处理器。
         */
        server &head(core::text::string_view pattern, handler_type handler);
        /** @brief Registers a POST handler.
         *  @brief 注册 POST 处理器。
         */
        server &post(core::text::string_view pattern, handler_type handler);
        /** @brief Registers a PUT handler.
         *  @brief 注册 PUT 处理器。
         */
        server &put(core::text::string_view pattern, handler_type handler);
        /** @brief Registers a PATCH handler.
         *  @brief 注册 PATCH 处理器。
         */
        server &patch(core::text::string_view pattern, handler_type handler);
        /** @brief Registers a DELETE handler.
         *  @brief 注册 DELETE 处理器。
         */
        server &delete_(core::text::string_view pattern, handler_type handler);
        /** @brief Registers a OPTIONS handler.
         *  @brief 注册 OPTIONS 处理器。
         */
        server &options(core::text::string_view pattern, handler_type handler);
        /** @brief Binds the address and serves requests.
         *  @brief 绑定地址并处理请求。
         */
        std::error_code listen_and_serve(const address &bind);
        /** @brief Binds the address. Port zero requests an available port.
         *  @brief 绑定地址。端口为零时请求分配可用端口。
         */
        std::error_code bind(const address &bind);
        /** @brief Returns the bound address.
         *  @brief 返回已绑定的地址。
         */
        RAINY_NODISCARD address local_address() const noexcept;
        /** @brief Serves requests until stopped or an error occurs.
         *  @brief 处理请求，直到服务停止或发生错误。
         */
        std::error_code serve();
        /** @brief Requests that the server stop.
         *  @brief 请求停止服务。
         */
        void stop() noexcept;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
    };
}
#endif
