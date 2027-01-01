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
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/websocket/client.hpp>
#include <rainy/networking/websocket/implements/connection.hpp>
#include <rainy/networking/websocket/implements/h2_transport.hpp>

namespace rainy::networking::websocket {
    namespace {
        class h2_client {
        public:
            explicit h2_client(const client_options &options) :
                connection{true, 65536, options.max_message_size, options.handshake_timeout} {
            }

            ~h2_client() {
                stop();
            }

            void stop() {
                if (worker.joinable()) {
                    connection.stop();
                    worker.join();
                }
            }

            http::http2::connection connection;
            foundation::concurrency::thread worker;
            core::memory::nebula_ptr<http::http2::stream_channel> stream;
            core::memory::nebula_ptr<implements::h2_transport> channel;
        };
    }

    struct client::state {
        explicit state(client_options value) : options{utility::move(value)} {
        }

        const client_options options;
        std::uint16_t handshake_status{};
        core::memory::nebula_ptr<implements::session> connection;
        core::memory::nebula_ptr<h2_client> h2;
    };

    client::client(client_options options) : state_{core::memory::make_nebula<state>(utility::move(options))} {
    }
    client::~client() = default;
    client::client(client &&right) noexcept = default;
    client &client::operator=(client &&right) noexcept = default;

    result client::connect(core::text::string_view url) {
        if (!state_) {
            return implements::operation_result(std::make_error_code(std::errc::not_connected));
        }
        if (is_open()) {
            return implements::operation_result(std::make_error_code(std::errc::already_connected));
        }
        state_->h2.reset();
        state_->connection.reset();
        state_->handshake_status = 0;
        const auto &options = state_->options;
        auto connection = core::memory::make_nebula<implements::session>(true, options.idle_timeout, options.max_message_size);
        std::error_code fallback_error;
        if (options.transport != transport_policy::http_1_1) {
            const auto scheme = url.find("://");
            const bool cleartext =
                scheme != core::text::string_view::npos && core::text::string(url.substr(0, scheme)).to_lower_copy() == "ws";
            if (!cleartext || options.transport == transport_policy::http_2) {
                auto h2 = core::memory::make_nebula<h2_client>(options);
                auto &wire = connection->wire;
                auto *driver = h2.get();
                http::request_target target;
                bool fallback = false;
                const auto limit = foundation::io::net::implements::after(options.handshake_timeout);
                auto error = implements::connect_h2_tls(wire, options, url, target, fallback, limit);
                if (!error) {
                    try {
                        h2->worker.start([driver, &wire] { driver->connection.run(wire); });
                    } catch (const std::system_error &failure) {
                        return implements::operation_result(failure.code());
                    }
                    error = h2->connection.wait_for_connect(limit);
                    fallback = error == std::errc::protocol_not_supported;
                }
                if (!error) {
                    http::header_fields fields;
                    if (!implements::build_h2_request(options, target, fields)) {
                        return implements::operation_result(std::make_error_code(std::errc::invalid_argument));
                    }
                    h2->stream =
                        h2->connection.open_connect("websocket", utility::move(fields), limit, state_->handshake_status, error);
                    bool compression = false;
                    if (!error && !implements::validate_h2_response(h2->stream->headers(), options.subprotocols, connection->selected,
                                                                    options.enable_permessage_deflate, compression)) {
                        error = std::make_error_code(std::errc::protocol_error);
                        h2->stream->reset(error);
                    }
                    if (!error) {
                        h2->channel = core::memory::make_nebula<implements::h2_transport>(*h2->stream);
                        connection->set_permessage_deflate(compression);
                        connection->mark_upgraded(*h2->channel);
                        state_->connection = utility::move(connection);
                        state_->h2 = utility::move(h2);
                        return implements::operation_result();
                    }
                }
                if (!fallback || options.transport == transport_policy::http_2) {
                    return implements::operation_result(error);
                }
                fallback_error = error;
                h2.reset();
                connection->wire.close();
            }
        }
        bool compression = false;
        if (const auto error = implements::connect_and_upgrade(connection->wire, options, url, connection->selected,
                                                               state_->handshake_status, compression)) {
            connection->discard();
            return implements::operation_result(fallback_error ? fallback_error : error);
        }
        connection->set_permessage_deflate(compression);
        connection->mark_upgraded();
        state_->connection = utility::move(connection);
        return implements::operation_result();
    }

    std::uint16_t client::handshake_status() const noexcept {
        return state_ ? state_->handshake_status : 0;
    }

    result client::send(message_type type, core::text::string_view payload) {
        return state_ && state_->connection ? state_->connection->send(type, payload)
                                            : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    result client::receive(message &out) {
        return state_ && state_->connection ? state_->connection->receive(out)
                                            : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    result client::ping(core::text::string_view payload) {
        return state_ && state_->connection ? state_->connection->ping(payload)
                                            : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    result client::close(close_code code, core::text::string_view reason) {
        if (!state_ || !state_->connection) {
            return implements::operation_result(std::make_error_code(std::errc::not_connected));
        }
        auto result = state_->connection->close(code, reason);
        if (state_->h2 && !state_->connection->is_open()) {
            state_->h2->stop();
            state_->connection->wire.close();
        }
        return result;
    }

    bool client::is_open() const noexcept {
        return state_ && state_->connection && state_->connection->is_open();
    }

    rain_fn client::negotiated_permessage_deflate() const noexcept -> bool {
        return state_ && state_->connection && state_->connection->negotiated_permessage_deflate();
    }

    transport_policy client::negotiated_transport() const noexcept {
        return is_open() ? state_->connection->negotiated_transport() : transport_policy::automatic;
    }

    core::text::string_view client::subprotocol() const noexcept {
        return state_ && state_->connection ? core::text::string_view{state_->connection->selected} : core::text::string_view{};
    }
}

namespace rainy::networking::websocket {

    rain_fn client::poll(message &out, bool &received, core::text::string &pong, std::chrono::milliseconds budget) -> std::error_code {
        return state_->connection->poll(out, received, pong, budget);
    }

    rain_fn client::abort_session() -> void {
        if (state_->connection) {
            state_->connection->discard();
        }
        if (state_->h2) {
            state_->h2->stop();
        }
    }
}
