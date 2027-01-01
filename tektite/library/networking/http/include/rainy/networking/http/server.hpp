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
#include <rainy/core/type_traits.hpp>
#include <rainy/networking/http/async.hpp>
#include <rainy/networking/http/options.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/response.hpp>
#include <system_error>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Configures the server certificate and client verification.
     *
     * @brief Binding requires a certificate chain and private key. Requiring a
     * client certificate also requires a CA file.
     *
     * \lang simp-chinese
     * @brief 配置服务端证书和客户端验证。
     *
     * @brief 绑定时必须提供证书链和私钥。要求客户端证书时还必须提供 CA 文件。
     */
    struct server_tls_options {
        core::text::string certificate_chain_file;
        core::text::string private_key_file;
        core::text::string ca_file;
        bool require_client_certificate{false};
    };

    /**
     * \lang english
     * @brief Configures server limits and security.
     *
     * @brief Aggregates protocol policy, optional TLS options, timeouts, and header
     * and body size limits for a server instance.
     *
     * \lang simp-chinese
     * @brief 配置服务端的限制和安全选项。
     *
     * @brief 聚合服务端实例使用的协议策略、可选的 TLS 选项、各类超时时间，
     * 以及请求头和请求体的大小限制。
     */
    struct server_options {
        protocol_policy protocol{protocol_policy::automatic};
        /**
         * \lang english
         * @brief Enables HTTPS when set and plain HTTP when empty.
         *
         * \lang simp-chinese
         * @brief 有值时启用 HTTPS，空值时使用明文 HTTP。
         */
        core::container::optional<server_tls_options> tls{};
        std::chrono::milliseconds request_timeout{30000};
        std::chrono::milliseconds idle_timeout{60000};
        /**
         * \lang english
         * @brief Sets the grace period for in-flight network operations before interrupting their connections.
         *
         * \lang simp-chinese
         * @brief 设置中断连接前留给在途网络操作的宽限期。
         */
        std::chrono::milliseconds shutdown_timeout{5000};
        std::size_t max_request_header_size{64u * 1024u};
        std::size_t max_request_body_size{16u * 1024u * 1024u};
        /**
         * \lang english
         * @brief Limits total bytes produced by a response source. Zero removes the limit.
         *
         * \lang simp-chinese
         * @brief 限制响应源产生的总字节数。零表示不限。
         */
        std::size_t max_response_body_size{0};
        /**
         * \lang english
         * @brief Enables negotiated gzip response compression when RAINY_HAS_COMPRESSION is set.
         * Responses with a strong ETag retain their original encoding and validator. If the client
         * rejects that encoding, the server returns 406. Weak ETags do not prevent compression.
         *
         * \lang simp-chinese
         * @brief 在设置 RAINY_HAS_COMPRESSION 时启用协商式 gzip 响应压缩。
         * 带强 ETag 的响应保留原始编码和验证器，跳过自动压缩。客户端拒绝该编码时返回 406。
         * 弱 ETag 不影响压缩协商。
         */
        bool enable_compression{false};
        /**
         * \lang english
         * @brief Minimum buffered body size for compression. Streaming sources skip this size check.
         *
         * \lang simp-chinese
         * @brief 可压缩的缓冲正文最小字节数。流式源跳过此大小检查。
         */
        std::size_t compression_min_size{1024};
        /**
         * \lang english
         * @brief Tunes the HTTP/2 SETTINGS advertised by connections of this server.
         *
         * \lang simp-chinese
         * @brief 调整此服务端连接公布的 HTTP/2 SETTINGS。
         */
        http2_options http2{};
    };
}

#if RAINY_HAS_CXX20
namespace rainy::networking::http::implements {
    template <typename Fx, typename Ty = void>
    struct is_async_handler : type_traits::helper::false_type {};

    template <typename Fx>
    struct is_async_handler<
        Fx, type_traits::other_trans::void_t<decltype(utility::declval<Fx &>()(utility::declval<const request &>()).as_promise())>>
        : type_traits::helper::true_type {};

    template <typename Fx>
    using enable_async_handler_t = type_traits::other_trans::enable_if_t<is_async_handler<Fx>::value, int>;
}
#endif

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Owns the HTTP server and its handlers.
     *
     * \lang simp-chinese
     * @brief 持有 HTTP 服务端及其处理器。
     */
    class RAINY_TOOLKIT_API server {
    public:
        /**
         * \lang english
         * @brief Handles a request and returns a response. Handlers may run concurrently.
         *
         * \lang simp-chinese
         * @brief 处理请求并返回响应。处理器可能并发执行。
         */
        using handler_type = functional::move_only_delegate<response(const request &)>;

        /**
         * \lang english
         * @brief Creates a server with the supplied options.
         *
         * \lang simp-chinese
         * @brief 使用指定选项创建服务端。
         */
        explicit server(server_options options = server_options{});

        /**
         * \lang english
         * @brief Releases server resources.
         *
         * \lang simp-chinese
         * @brief 释放服务端资源。
         */
        ~server();

        /**
         * \lang english
         * @brief Transfers ownership of the server state.
         *
         * \lang simp-chinese
         * @brief 转移服务端状态的所有权。
         */
        server(server &&right) noexcept;
        /**
         * \lang english
         * @brief Transfers ownership from another server.
         *
         * \lang simp-chinese
         * @brief 从另一个服务端转移所有权。
         */
        server &operator=(server &&right) noexcept;

        server(const server &) = delete;
        server &operator=(const server &) = delete;

        /**
         * \lang english
         * @brief Registers a handler for a method and path pattern.
         *
         * \lang simp-chinese
         * @brief 注册指定方法和路径模式的处理器。
         */
        server &route(core::text::string_view method, core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers a GET handler.
         *
         * \lang simp-chinese
         * @brief 注册 GET 处理器。
         */
        server &get(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers a HEAD handler.
         *
         * \lang simp-chinese
         * @brief 注册 HEAD 处理器。
         */
        server &head(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers a POST handler.
         *
         * \lang simp-chinese
         * @brief 注册 POST 处理器。
         */
        server &post(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers a PUT handler.
         *
         * \lang simp-chinese
         * @brief 注册 PUT 处理器。
         */
        server &put(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers a PATCH handler.
         *
         * \lang simp-chinese
         * @brief 注册 PATCH 处理器。
         */
        server &patch(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers a DELETE handler.
         *
         * \lang simp-chinese
         * @brief 注册 DELETE 处理器。
         */
        server &delete_(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Registers an OPTIONS handler.
         *
         * \lang simp-chinese
         * @brief 注册 OPTIONS 处理器。
         */
        server &options(core::text::string_view pattern, handler_type handler);

        /**
         * \lang english
         * @brief Binds the address and serves requests.
         *
         * \lang simp-chinese
         * @brief 绑定地址并处理请求。
         */
        std::error_code listen_and_serve(const address &endpoint);

        /**
         * \lang english
         * @brief Binds the address. Port zero requests an available port.
         *
         * \lang simp-chinese
         * @brief 绑定地址。端口为零时请求分配可用端口。
         */
        std::error_code bind(const address &bind);

        /**
         * \lang english
         * @brief Returns the bound address.
         *
         * \lang simp-chinese
         * @brief 返回已绑定的地址。
         */
        RAINY_NODISCARD address local_address() const noexcept;

        /**
         * \lang english
         * @brief Takes a snapshot of HTTP/2 statistics owned by this server. Other servers are not included.
         *
         * \lang simp-chinese
         * @brief 获取此服务端持有的 HTTP/2 统计快照，不包含其他服务端。
         */
        rain_fn http2_snapshot() const noexcept -> http2_statistics;

        /**
         * \lang english
         * @brief Serves requests until stopped or an error occurs.
         *
         * @brief On shutdown, the server interrupts connections that exceed the
         * grace period and waits for synchronous handlers to return.
         *
         * \lang simp-chinese
         * @brief 处理请求，直到服务停止或发生错误。
         *
         * @brief 停止时会中断超过宽限期的连接，并等待同步处理器返回。
         */
        std::error_code serve();

        /**
         * \lang english
         * @brief Requests that the server stop.
         *
         * \lang simp-chinese
         * @brief 请求停止服务。
         */
        void stop() noexcept;

        using next_handler = functional::delegate<response()>;
        using middleware = functional::move_only_delegate<response(const request &, const next_handler &)>;
#if RAINY_HAS_CXX20
        using async_handler = functional::move_only_delegate<foundation::coroutine::task<response>(const request &)>;
#endif
        rain_fn use(middleware filter) -> server &;
        rain_fn group(core::text::string_view prefix, functional::move_only_delegate<void(server &)> configure) -> server &;
#if RAINY_HAS_CXX20
        rain_fn async_route(core::text::string_view method, core::text::string_view pattern, async_handler handler) -> server &;
        rain_fn async_serve() -> foundation::coroutine::promise<std::error_code>;

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn get(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("GET", pattern, utility::forward<Fx>(handler));
        }

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn post(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("POST", pattern, utility::forward<Fx>(handler));
        }

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn head(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("HEAD", pattern, utility::forward<Fx>(handler));
        }

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn put(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("PUT", pattern, utility::forward<Fx>(handler));
        }

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn patch(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("PATCH", pattern, utility::forward<Fx>(handler));
        }

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn delete_(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("DELETE", pattern, utility::forward<Fx>(handler));
        }

        template <typename Fx, implements::enable_async_handler_t<Fx> = 0>
        rain_fn options(core::text::string_view pattern, Fx &&handler) -> server & {
            return async_route("OPTIONS", pattern, utility::forward<Fx>(handler));
        }
#endif
    private:
        struct state;
        core::memory::shared_ptr<state> state_;
        static rain_fn serve_state(core::memory::shared_ptr<state> state_) -> std::error_code;
    };
}
#endif
