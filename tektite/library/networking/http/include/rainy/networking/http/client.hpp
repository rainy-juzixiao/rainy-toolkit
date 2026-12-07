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
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/networking/http/options.hpp>
#include <rainy/networking/http/result.hpp>
#include <rainy/networking/http/url.hpp>

namespace rainy::networking::http {
    /** @brief Configures client certificates and peer verification.
     *  @brief 配置客户端证书和对端验证。
     */
    struct client_tls_options {
        core::text::string ca_file;
        core::text::string client_certificate_file;
        core::text::string client_private_key_file;
        core::text::string server_name;
        bool verify_peer{true};
        bool verify_hostname{true};
    };

    /** @brief Controls which redirects may be followed.
     *  @brief 控制允许跟随的重定向。
     */
    enum class redirect_policy {
        never,
        same_origin,
        always
    };

    /** @brief Configures HTTP requests made by the client.
     *  @brief 配置客户端发出的 HTTP 请求。
     */
    struct client_options {
        protocol_policy protocol{protocol_policy::automatic};
        redirect_policy redirects{redirect_policy::never};
        std::size_t max_redirects{10};
        std::chrono::milliseconds timeout{30000};
        std::size_t max_response_body_size{16u * 1024u * 1024u};
        client_tls_options tls{};
    };

    /** @brief Owns the state of an HTTP client.
     *  @brief 持有 HTTP 客户端的状态。
     */
    class RAINY_TOOLKIT_API client {
    public:
        /** @brief Creates a client with default options.
         *  @brief 使用默认选项创建客户端。
         */
        client();
        /** @brief Creates a client with the supplied options.
         *  @brief 使用指定选项创建客户端。
         */
        explicit client(client_options options);
        /** @brief Creates a client with a base URL.
         *  @brief 使用基础 URL 创建客户端。
         */
        explicit client(core::text::string_view base_url, client_options options = client_options{});
        /** @brief Releases the client state.
         *  @brief 释放客户端状态。
         */
        ~client();
        /** @brief Transfers ownership of the client state.
         *  @brief 转移客户端状态的所有权。
         */
        client(client &&right) noexcept;
        client &operator=(client &&right) noexcept;

        client(const client &) = delete;
        client &operator=(const client &) = delete;

        /** @brief Sends a GET request.
         *  @brief 发送 GET 请求。
         */
        result get(core::text::string_view url, const header_fields &headers = {});
        /** @brief Sends a HEAD request.
         *  @brief 发送 HEAD 请求。
         */
        result head(core::text::string_view url, const header_fields &headers = {});
        /** @brief Sends a POST request.
         *  @brief 发送 POST 请求。
         */
        result post(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                    const header_fields &headers = {});
        /** @brief Sends a PUT request.
         *  @brief 发送 PUT 请求。
         */
        result put(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                   const header_fields &headers = {});
        /** @brief Sends a PATCH request.
         *  @brief 发送 PATCH 请求。
         */
        result patch(core::text::string_view url, core::text::string_view body, core::text::string_view content_type = {},
                     const header_fields &headers = {});
        /** @brief Sends a DELETE request.
         *  @brief 发送 DELETE 请求。
         */
        result delete_(core::text::string_view url, const header_fields &headers = {});
        /** @brief Sends a OPTIONS request.
         *  @brief 发送 OPTIONS 请求。
         */
        result options(core::text::string_view url, const header_fields &headers = {});
        /** @brief Sends a request. HTTP error status codes are returned as responses.
         *  @brief 发送请求。HTTP 错误状态码作为响应返回。
         */
        result send(const request &message);
        /** @brief Releases idle resources held by the client.
         *  @brief 释放客户端持有的空闲资源。
         */
        void close_idle_connections() noexcept;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
    };
}
#endif
