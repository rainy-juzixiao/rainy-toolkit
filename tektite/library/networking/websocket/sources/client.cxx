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
#include <rainy/networking/websocket/client.hpp>
#include <rainy/networking/websocket/implements/connection.hpp>

namespace rainy::networking::websocket {
    struct client::state {
        explicit state(client_options value) : options{utility::move(value)} {
        }

        const client_options options;
        std::uint16_t handshake_status{};
        core::memory::nebula_ptr<implements::session> connection;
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
        state_->connection.reset();
        state_->handshake_status = 0;
        auto connection = core::memory::make_nebula<implements::session>(true, state_->options.idle_timeout,
                                                                        state_->options.max_message_size);
        if (const auto error = implements::connect_and_upgrade(connection->wire, state_->options, url, connection->selected,
                                                                state_->handshake_status)) {
            connection->discard();
            return implements::operation_result(error);
        }
        connection->mark_upgraded();
        state_->connection = utility::move(connection);
        return implements::operation_result();
    }

    std::uint16_t client::handshake_status() const noexcept {
        return state_ ? state_->handshake_status : 0;
    }

    result client::send(message_type type, core::text::string_view payload) {
        return is_open() ? state_->connection->send(type, payload)
                         : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    result client::receive(message &out) {
        return is_open() ? state_->connection->receive(out)
                         : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    result client::ping(core::text::string_view payload) {
        return is_open() ? state_->connection->ping(payload)
                         : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    result client::close(close_code code, core::text::string_view reason) {
        return is_open() ? state_->connection->close(code, reason)
                         : implements::operation_result(std::make_error_code(std::errc::not_connected));
    }

    bool client::is_open() const noexcept {
        return state_ && state_->connection && state_->connection->is_open();
    }

    core::text::string_view client::subprotocol() const noexcept {
        return state_ && state_->connection ? core::text::string_view{state_->connection->selected} : core::text::string_view{};
    }
}
