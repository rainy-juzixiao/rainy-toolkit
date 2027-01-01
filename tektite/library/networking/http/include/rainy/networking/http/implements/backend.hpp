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
#ifndef RAINY_NETWORKING_HTTP_BACKEND_HPP
#define RAINY_NETWORKING_HTTP_BACKEND_HPP

#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/server.hpp>

namespace rainy::networking::http::implements {
    enum class feature_error {
        http3_unavailable = 1
    };

    RAINY_TOOLKIT_API const std::error_category &feature_category() noexcept;
    RAINY_TOOLKIT_API std::error_code make_error_code(feature_error value) noexcept;

    class proxy_routes;

    using deadline = std::chrono::steady_clock::time_point;
    using request_dispatch = functional::move_only_delegate<response(request &)>;

    class client_backend {
    public:
        virtual ~client_backend() = default;
        virtual result send(const request &message, deadline limit) = 0;
        virtual result send(const request &message, select_body_sink &select, deadline limit) = 0;
        virtual void close_idle() noexcept = 0;
        virtual http_version negotiated_version() const noexcept = 0;

        virtual rain_fn http2_snapshot() const noexcept -> http2_statistics {
            return {};
        }
    };

    class server_backend {
    public:
        virtual ~server_backend() = default;
        virtual std::error_code bind(const address &endpoint) = 0;
        virtual address local_address() const noexcept = 0;
        virtual std::error_code serve(request_dispatch dispatch) = 0;
        virtual void stop() noexcept = 0;

        virtual rain_fn http2_snapshot() const noexcept -> http2_statistics {
            return {};
        }
    };

    class protocol_factory {
    public:
        virtual ~protocol_factory() = default;
        virtual core::memory::nebula_ptr<client_backend> make_client(const core::text::string &scheme, const core::text::string &host,
                                                                     std::uint16_t port, const client_options &options,
                                                                     std::error_code &error) = 0;
        virtual core::memory::nebula_ptr<server_backend> make_server(const server_options &options, std::error_code &error) = 0;
    };
    protocol_factory &protocols() noexcept;
}
#endif
