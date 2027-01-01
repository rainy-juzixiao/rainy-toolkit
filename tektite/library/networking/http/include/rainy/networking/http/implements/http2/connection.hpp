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
#ifndef RAINY_NETWORKING_HTTP_HTTP2_CONNECTION_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_CONNECTION_HPP

#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/backend.hpp>
#include <rainy/networking/http/implements/http2/stream_channel.hpp>

namespace rainy::networking::http::http2 {
    struct statistics;

    rain_fn validate_options(const http2_options &options) noexcept -> bool;

    class RAINY_TOOLKIT_API connection {
    public:
        connection(bool client, std::size_t header_limit, std::size_t body_limit, std::chrono::milliseconds request_timeout,
                   bool preface_received = false, bool enable_connect = false, std::size_t response_limit = 0,
                   http2_options options = http2_options{}, statistics *counters = nullptr);
        ~connection();
        connection(const connection &) = delete;
        connection &operator=(const connection &) = delete;

        result send(const request &message, implements::deadline limit);
        result send(const request &message, implements::select_body_sink &select, implements::deadline limit);
        using connect_handler = functional::move_only_delegate<void(stream_channel &)>;
        void accept_connect(connect_handler handler);
        std::error_code wait_for_connect(implements::deadline limit);
        core::memory::nebula_ptr<stream_channel> open_connect(core::text::string_view protocol, header_fields headers,
                                                            implements::deadline limit, std::uint16_t &status,
                                                            std::error_code &error);
        bool can_accept() const noexcept;
        bool close_if_idle();
        bool closed() const noexcept;
        void stop() noexcept;
        rain_fn fail_start(std::error_code error) noexcept -> void;
        rain_fn run(foundation::io::net::implements::deadline_stream &wire, const core::concurrency::atomic<bool> *shutdown = nullptr,
                    std::chrono::milliseconds grace = std::chrono::milliseconds{0}) noexcept -> std::error_code;
        void dispatch(const implements::request_dispatch &handler);

    private:
        friend class stream_channel;
        rain_fn send_body(const request &message, implements::select_body_sink *select, implements::deadline limit) -> result;
        struct state;
        core::memory::nebula_ptr<state> state_;
    };

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(client_options options, implements::proxy_routes routes);
    rain_fn make_server_backend(server_options options, std::error_code &error)
        -> core::memory::nebula_ptr<implements::server_backend>;
}
#endif
