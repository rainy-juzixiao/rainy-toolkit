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
#ifndef RAINY_NETWORKING_HTTP_CLIENT_HPP
#define RAINY_NETWORKING_HTTP_CLIENT_HPP
#include <rainy/core/container/optional.hpp>
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/networking/http/async.hpp>
#include <rainy/networking/http/options.hpp>
#include <rainy/networking/http/proxy.hpp>
#include <rainy/networking/http/result.hpp>
#include <rainy/networking/http/url.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Configures client certificates and peer verification.
     *
     * @brief Holds the CA file, client certificate, private key, server name,
     * and peer/hostname verification switches used by the client.
     *
     * \lang simp-chinese
     * @brief 配置客户端证书和对端验证。
     *
     * @brief 保存客户端使用的 CA 文件、客户端证书、私钥、服务器名称，
     * 以及对端验证和主机名验证开关。
     */
    struct client_tls_options {
        core::text::string ca_file;
        core::text::string client_certificate_file;
        core::text::string client_private_key_file;
        core::text::string server_name;
        bool verify_peer{true};
        bool verify_hostname{true};
    };

    /**
     * \lang english
     * @brief Controls which redirects may be followed.
     *
     * \lang simp-chinese
     * @brief 控制允许跟随的重定向。
     */
    enum class redirect_policy {
        never,
        same_origin,
        always
    };

    /**
     * \lang english
     * @brief Configures HTTP requests made by the client.
     *
     * @brief Aggregates protocol policy, redirect policy, timeout, response body
     * size limit, and TLS options for a client instance.
     *
     * \lang simp-chinese
     * @brief 配置客户端发出的 HTTP 请求。
     *
     * @brief 聚合客户端实例使用的协议策略、重定向策略、超时时间、
     * 响应体大小上限以及 TLS 选项。
     */
    struct client_options {
        protocol_policy protocol{protocol_policy::automatic};
        redirect_policy redirects{redirect_policy::never};
        std::size_t max_redirects{10};
        std::chrono::milliseconds timeout{30000};
        /**
         * \lang english
         * @brief Limits total response bytes for both receive modes. Zero removes the limit.
         *
         * \lang simp-chinese
         * @brief 限制两种接收方式的响应正文总字节数。零表示不限。
         */
        std::size_t max_response_body_size{16u * 1024u * 1024u};
        client_tls_options tls{};
        /**
         * \lang english
         * @brief Configures an optional proxy for this client.
         *
         * \lang simp-chinese
         * @brief 为此客户端配置可选代理。
         */
        core::container::optional<proxy_options> proxy{};
        /**
         * \lang english
         * @brief Decodes gzip responses and adds Accept-Encoding: gzip when that header is absent.
         *
         * @brief Requires RAINY_HAS_COMPRESSION. Other content codings and 206/Content-Range responses are delivered unchanged.
         *
         * \lang simp-chinese
         * @brief 解压 gzip 响应，并在缺少 Accept-Encoding 时自动添加 Accept-Encoding: gzip。
         *
         * @brief 需要 RAINY_HAS_COMPRESSION。其他内容编码以及 206/Content-Range 分段响应保持原样交付。
         */
        bool auto_decompress{false};
        /**
         * \lang english
         * @brief Limits decoded response bytes independently from the wire limit. Zero removes the limit.
         *
         * \lang simp-chinese
         * @brief 独立于传输字节限额限制解压后的响应字节数。零表示不限。
         */
        std::size_t max_decoded_body_size{16u * 1024u * 1024u};
        /**
         * \lang english
         * @brief Enables this client's private in-memory cookie jar. Disabled by default.
         *
         * @brief Each response, including intermediate redirect responses, stores every Set-Cookie
         * field independently. Matched cookies are recomputed for every request hop, explicit
         * Cookie headers take priority on the original request, and cross-origin redirects never
         * forward the original Cookie or Authorization.
         *
         * \lang simp-chinese
         * @brief 启用此客户端私有的内存 Cookie 容器。默认关闭。
         *
         * @brief 每个响应（包括重定向中间响应）都会独立保存每个 Set-Cookie 字段。每一跳请求都会
         * 重新匹配 Cookie；原始请求中显式设置的 Cookie 优先；跨源重定向绝不转发原来的 Cookie 或 Authorization。
         */
        bool enable_cookies{false};
        /**
         * \lang english
         * @brief Tunes the HTTP/2 SETTINGS advertised by connections of this client.
         *
         * \lang simp-chinese
         * @brief 调整此客户端连接公布的 HTTP/2 SETTINGS。
         */
        http2_options http2{};
    };

    /**
     * \lang english
     * @brief Owns the state of an HTTP client.
     *
     * \lang simp-chinese
     * @brief 持有 HTTP 客户端的状态。
     */
    class RAINY_TOOLKIT_API client {
    public:
        /**
         * \lang english
         * @brief Creates a client with default options.
         *
         * \lang simp-chinese
         * @brief 使用默认选项创建客户端。
         */
        client();

        /**
         * \lang english
         * @brief Creates a client with the supplied options.
         *
         * \lang simp-chinese
         * @brief 使用指定选项创建客户端。
         */
        explicit client(client_options options);

        /**
         * \lang english
         * @brief Creates a client with a base URL.
         *
         * \lang simp-chinese
         * @brief 使用基础 URL 创建客户端。
         */
        explicit client(core::text::string_view base_url, client_options options = client_options{});

        /**
         * \lang english
         * @brief Releases the client state.
         *
         * \lang simp-chinese
         * @brief 释放客户端状态。
         */
        ~client();

        /**
         * \lang english
         * @brief Transfers ownership of the client state.
         *
         * \lang simp-chinese
         * @brief 转移客户端状态的所有权。
         */
        client(client &&right) noexcept;
        /**
         * \lang english
         * @brief Transfers ownership from another client.
         *
         * \lang simp-chinese
         * @brief 从另一个客户端转移所有权。
         */
        client &operator=(client &&right) noexcept;

        client(const client &) = delete;
        client &operator=(const client &) = delete;

        /**
         * \lang english
         * @brief Sends a GET request.
         *
         * \lang simp-chinese
         * @brief 发送 GET 请求。
         */
        result get(core::text::string_view url, const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends a HEAD request.
         *
         * \lang simp-chinese
         * @brief 发送 HEAD 请求。
         */
        result head(core::text::string_view url, const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends a POST request.
         *
         * \lang simp-chinese
         * @brief 发送 POST 请求。
         */
        result post(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                    const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends a PUT request.
         *
         * \lang simp-chinese
         * @brief 发送 PUT 请求。
         */
        result put(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                   const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends a PATCH request.
         *
         * \lang simp-chinese
         * @brief 发送 PATCH 请求。
         */
        result patch(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                     const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends a DELETE request.
         *
         * \lang simp-chinese
         * @brief 发送 DELETE 请求。
         */
        result delete_(core::text::string_view url, const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends an OPTIONS request.
         *
         * \lang simp-chinese
         * @brief 发送 OPTIONS 请求。
         */
        result options(core::text::string_view url, const header_fields &headers = {});

        /**
         * \lang english
         * @brief Sends a request. HTTP error status codes are returned as responses.
         *
         * \lang simp-chinese
         * @brief 发送请求。HTTP 错误状态码作为响应返回。
         */
        result send(const request &message);

        /**
         * \lang english
         * @brief Passes the final response body to a sink as bytes arrive.
         *
         * \lang simp-chinese
         * @brief 收到最终响应的字节时将其交给接收回调。
         */
        result send(const request &message, body_sink sink);

        /**
         * \lang english
         * @brief Releases idle resources held by the client.
         *
         * \lang simp-chinese
         * @brief 释放客户端持有的空闲资源。
         */
        void close_idle_connections() noexcept;

        /**
         * \lang english
         * @brief Removes all cookies stored by this client.
         *
         * \lang simp-chinese
         * @brief 清除此客户端保存的全部 Cookie。
         */
        rain_fn clear_cookies() noexcept -> void;

        /**
         * \lang english
         * @brief Takes a snapshot of HTTP/2 statistics owned by this client. Other clients are not included.
         *
         * \lang simp-chinese
         * @brief 获取此客户端持有的 HTTP/2 统计快照，不包含其他客户端。
         */
        rain_fn http2_snapshot() const noexcept -> http2_statistics;

#if RAINY_HAS_CXX20
        rain_fn async_send(request message) -> async_result;
        rain_fn async_get(core::text::string_view url, const header_fields &headers = {}) -> async_result;
        rain_fn async_post(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                           const header_fields &headers = {}) -> async_result;
#endif

    private:
        rain_fn send_impl(const request &message, body_sink *sink) -> result;
        struct state;
        core::memory::shared_ptr<state> state_;
        explicit client(core::memory::shared_ptr<state> shared) : state_(utility::move(shared)) {
        }
    };
}
#endif
