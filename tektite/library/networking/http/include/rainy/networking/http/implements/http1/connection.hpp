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
#ifndef RAINY_NETWORKING_HTTP_HTTP1_CONNECTION_HPP
#define RAINY_NETWORKING_HTTP_HTTP1_CONNECTION_HPP

#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/backend.hpp>
#include <rainy/networking/http/implements/http1/core.hpp>

namespace rainy::networking::http::http1 {
    class connection final : public foundation::io::net::implements::deadline_stream {
    public:
        std::error_code handshake(foundation::io::net::ssl::context &context, const core::text::string &name = {},
                                  const bool verify_hostname = false, const core::text::string_view expected = "http/1.1") {
            return deadline_stream::handshake(context, name, verify_hostname, expected);
        }

        void set_request_deadline(const implements::deadline idle_limit, const std::chrono::milliseconds request_timeout,
                                  const core::concurrency::atomic<bool> &stop) noexcept {
            if (input.buffered()) {
                set_deadline(foundation::io::net::implements::after(request_timeout));
            } else {
                set_read_deadline(idle_limit, request_timeout, stop);
            }
        }

        void finish_waiting_for_request() noexcept {
            finish_waiting_for_read();
        }

        bool readable() const noexcept {
            return input.buffered() || deadline_stream::readable();
        }

        bool reusable() const noexcept {
            return !input.buffered() && deadline_stream::reusable();
        }

        reader input;
        bool cleartext_protocol_selected{false};
    };

    std::size_t write_wire(connection &stream, const core::text::string &wire, std::error_code &error);

    class listener final : public foundation::io::net::implements::deadline_listener {
    public:
        std::error_code bind(const address &requested, address &bound);
        core::memory::nebula_ptr<connection> accept(const core::concurrency::atomic<bool> &stop, implements::deadline limit,
                                                    std::error_code &error);
    };

    std::error_code configure_tls(foundation::io::net::ssl::context &context, const client_tls_options &options);
    std::error_code configure_tls(foundation::io::net::ssl::context &context, const server_tls_options &options);

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(client_options options, implements::proxy_routes routes);
    void seed_client_connection(implements::client_backend &backend, const request_target &target,
                                core::memory::nebula_ptr<connection> stream);
    using multiplexed_dispatch = bool (*)(foundation::io::net::implements::deadline_stream &wire,
                                          core::memory::shared_ptr<implements::request_dispatch> dispatcher,
                                          const server_options &options, const core::concurrency::atomic<bool> &shutdown,
                                          bool preface_received, void *context);
    rain_fn make_server_backend(server_options options, std::error_code &error, multiplexed_dispatch multiplex = nullptr,
                                void *multiplex_context = nullptr) -> core::memory::nebula_ptr<implements::server_backend>;
}
#endif
