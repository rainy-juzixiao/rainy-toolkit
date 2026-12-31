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
#include <limits>
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/networking/websocket/implements/connection.hpp>
#include <rainy/networking/websocket/implements/utf8.hpp>

namespace rainy::networking::websocket::implements {
    namespace {
        using foundation::io::net::implements::after;

        std::error_code not_connected() noexcept {
            return std::make_error_code(std::errc::not_connected);
        }

        rain_fn maximum_wire_size(const std::size_t limit) noexcept -> std::size_t {
            const auto overhead = limit / 8 + 1024;
            const auto maximum = (std::numeric_limits<std::size_t>::max)();
            return limit > maximum - overhead ? maximum : limit + overhead;
        }
    }

    result operation_result(std::error_code error) {
        return error ? result{error} : result{http::response{}};
    }

    session::session(bool client, std::chrono::milliseconds timeout, std::size_t limit) noexcept :
        client_{client}, timeout_{timeout}, limit_{limit} {
    }

    void session::attach_stop(const core::concurrency::atomic<bool> &stop, const deadline &limit) noexcept {
        stop_ = &stop;
        shutdown_limit_ = &limit;
        channel_->set_cancel_flag(stop);
    }

    void session::mark_upgraded() {
        pending_ = wire.input.release_buffered();
        open_.store(true);
    }

    void session::mark_upgraded(message_channel &channel) noexcept {
        channel_ = &channel;
        open_.store(true);
    }

    rain_fn session::set_permessage_deflate(const bool enabled) noexcept -> void {
        compression_ = enabled;
    }

    transport_policy session::negotiated_transport() const noexcept {
        return is_open() ? (channel_ == &h1_ ? transport_policy::http_1_1 : transport_policy::http_2)
                         : transport_policy::automatic;
    }

    bool session::is_open() const noexcept {
        return open_.load() && !channel_->failed();
    }

    std::error_code session::closed_error() const noexcept {
        return channel_->failed() ? std::make_error_code(std::errc::connection_aborted) : not_connected();
    }

    rain_fn session::transmit(opcode code, core::text::string_view payload, deadline limit, bool compressed) -> std::error_code {
        channel_->set_deadline(limit);
        channel_->set_cancel_flag(no_cancel_);
        return write_frame(*channel_, code, payload, client_, compressed);
    }

    rain_fn session::compressed_wire_limit() const noexcept -> std::size_t {
        return maximum_wire_size(limit_);
    }

    void session::finish(bool graceful) noexcept {
        open_.store(false);
        foundation::concurrency::unique_lock lock(socket_mutex_);
        channel_->finish(graceful);
    }

    void session::interrupt() noexcept {
        foundation::concurrency::unique_lock lock(socket_mutex_);
        open_.store(false);
        channel_->interrupt();
    }

    void session::discard() noexcept {
        foundation::concurrency::unique_lock lock(operation_mutex_);
        finish(false);
    }

    void session::shutdown_locked(deadline limit) {
        if (is_open()) {
            const auto error = transmit(opcode::close, close_payload(close_code::going_away, {}), limit);
            finish(!error);
        }
    }

    void session::request_shutdown(deadline limit) {
        foundation::concurrency::unique_lock lock(operation_mutex_, foundation::concurrency::try_to_lock);
        if (lock.owns_lock()) {
            shutdown_locked(limit);
        }
    }

    result session::send(message_type type, core::text::string_view payload) {
        foundation::concurrency::unique_lock lock(operation_mutex_);
        if (!is_open()) {
            return operation_result(closed_error());
        }
        if (stop_->load()) {
            return operation_result(std::make_error_code(std::errc::operation_canceled));
        }
        if (type != message_type::text && type != message_type::binary) {
            return operation_result(std::make_error_code(std::errc::invalid_argument));
        }
        if (payload.size() > limit_) {
            return operation_result(std::make_error_code(std::errc::message_size));
        }
        if (type == message_type::text && !valid_utf8(payload)) {
            return operation_result(std::make_error_code(std::errc::illegal_byte_sequence));
        }
        const auto code = type == message_type::text ? opcode::text : opcode::binary;
#if RAINY_HAS_COMPRESSION
        if (compression_) {
            core::text::string compressed;
            if (const auto compression_error = encoder_.compress(payload, compressed)) {
                finish(false);
                return operation_result(compression_error);
            }
            const auto error = transmit(code, compressed, after(timeout_), true);
            if (error) {
                finish(false);
            }
            return operation_result(error);
        }
#endif
        const auto error = transmit(code, payload, after(timeout_));
        if (error) {
            finish(false);
        }
        return operation_result(error);
    }

    result session::ping(core::text::string_view payload) {
        foundation::concurrency::unique_lock lock(operation_mutex_);
        if (!is_open()) {
            return operation_result(closed_error());
        }
        if (stop_->load()) {
            return operation_result(std::make_error_code(std::errc::operation_canceled));
        }
        if (payload.size() > 125) {
            return operation_result(std::make_error_code(std::errc::message_size));
        }
        const auto error = transmit(opcode::ping, payload, after(timeout_));
        if (error) {
            finish(false);
        }
        return operation_result(error);
    }

    std::error_code session::fail(std::error_code error, deadline limit, bool awaiting_close) {
        if (error == std::errc::operation_canceled && stop_->load() && !awaiting_close) {
            shutdown_locked(*shutdown_limit_);
            return error;
        }
        close_code code;
        if (error == std::errc::protocol_error) {
            code = close_code::protocol_error;
        } else if (error == std::errc::message_size) {
            code = close_code::message_too_big;
        } else if (error == std::errc::illegal_byte_sequence) {
            code = close_code::invalid_payload;
        } else {
            finish(false);
            return error;
        }
        const bool notified = !awaiting_close && !transmit(opcode::close, close_payload(code, {}), limit);
        if (notified && channel_ == &h1_ && (error == std::errc::message_size || error == std::errc::protocol_error)) {
            // A rejected frame may still have unread bytes. Closing TCP with those bytes
            // queued can reset the connection before the peer receives our Close frame.
            // Bound both time and bytes independently of the untrusted frame length.
            channel_->set_deadline((core::algorithm::min)(limit, after(std::chrono::milliseconds{50})));
            char discard[4096];
            std::error_code ignored;
            for (unsigned i = 0; i < 16; ++i) {
                if (channel_->read_some({discard, sizeof(discard)}, ignored) == 0 || ignored) {
                    break;
                }
            }
        }
        if (error == std::errc::protocol_error && channel_ != &h1_) {
            open_.store(false);
            foundation::concurrency::unique_lock lock(socket_mutex_);
            channel_->reset(error);
        } else {
            finish(notified);
        }
        return error;
    }

    std::error_code session::handle_control(const frame &value, deadline limit, bool awaiting_close) {
        if (value.code == opcode::pong) {
            return {};
        }
        if (value.code == opcode::ping) {
            const auto error = transmit(opcode::pong, value.payload, limit);
            if (error) {
                finish(false);
            }
            return error;
        }
        const core::text::string_view payload{value.payload};
        if (payload.size() == 1 || (payload.size() >= 2 && !valid_close_code(read_close_code(payload)))) {
            return fail(std::make_error_code(std::errc::protocol_error), limit, awaiting_close);
        }
        if (payload.size() >= 2 && !valid_utf8(payload.substr(2))) {
            return fail(std::make_error_code(std::errc::illegal_byte_sequence), limit, awaiting_close);
        }
        const auto close_limit = (core::algorithm::min)(limit, after(std::chrono::seconds{1}));
        auto error = awaiting_close ? std::error_code{} : transmit(opcode::close, payload, close_limit);
        if (!error) {
            channel_->close_write();
            channel_->set_deadline(close_limit);
            channel_->set_cancel_flag(no_cancel_);
            error = channel_->finish_read();
        }
        finish(!error);
        return error ? error : std::make_error_code(std::errc::operation_canceled);
    }

    std::error_code session::receive_locked(message *out, deadline limit, bool awaiting_close) {
        message current;
        bool fragmented = false;
        bool compressed = false;
        while (true) {
            if (stop_->load() || foundation::io::net::implements::clock::now() >= limit) {
                const auto error = stop_->load() ? std::errc::operation_canceled : std::errc::timed_out;
                return fail(std::make_error_code(error), limit, awaiting_close);
            }
            channel_->set_deadline(limit);
            channel_->set_cancel_flag(*stop_);
            const bool first = !fragmented;
            const bool compressed_message = first ? compression_ : compressed;
            const auto wire_limit = compressed_message ? compressed_wire_limit() : limit_;
            const auto remaining = current.data.size() < wire_limit ? wire_limit - current.data.size() : std::size_t{0};
            frame value;
            if (const auto error = read_frame(*channel_, pending_, value, !client_, fragmented, remaining, compression_ && first)) {
                return fail(error, limit, awaiting_close);
            }
            if (control(value.code)) {
                if (const auto error = handle_control(value, limit, awaiting_close)) {
                    return error;
                }
                continue;
            }
            if (first) {
                current.type = value.code == opcode::text ? message_type::text : message_type::binary;
                current.data = utility::move(value.payload);
                compressed = value.compressed;
                if (!compressed && current.data.size() > limit_) {
                    return fail(std::make_error_code(std::errc::message_size), limit, awaiting_close);
                }
            } else {
                current.data += value.payload;
            }
            fragmented = !value.final;
            if (!fragmented) {
                if (compressed) {
                    core::text::string decoded;
#if RAINY_HAS_COMPRESSION
                    if (const auto error = decoder_.decompress(current.data, decoded, limit_)) {
                        return fail(error, limit, awaiting_close);
                    }
#else
                    return fail(std::make_error_code(std::errc::protocol_error), limit, awaiting_close);
#endif
                    current.data = utility::move(decoded);
                    compressed = false;
                }
                if (current.type == message_type::text && !valid_utf8(current.data)) {
                    return fail(std::make_error_code(std::errc::illegal_byte_sequence), limit, awaiting_close);
                }
                if (out) {
                    *out = utility::move(current);
                    return {};
                }
                current.data.clear();
            }
        }
    }

    result session::receive(message &out) {
        foundation::concurrency::unique_lock lock(operation_mutex_);
        return operation_result(is_open() ? receive_locked(&out, after(timeout_), false) : closed_error());
    }

    result session::close(close_code code, core::text::string_view reason) {
        foundation::concurrency::unique_lock lock(operation_mutex_);
        if (!is_open()) {
            return operation_result(closed_error());
        }
        if (!valid_close_code(static_cast<std::uint16_t>(code)) || reason.size() > 123) {
            return operation_result(std::make_error_code(std::errc::invalid_argument));
        }
        if (!valid_utf8(reason)) {
            return operation_result(std::make_error_code(std::errc::illegal_byte_sequence));
        }
        if (stop_->load()) {
            shutdown_locked(*shutdown_limit_);
            return operation_result(std::make_error_code(std::errc::operation_canceled));
        }
        const auto limit = after(std::chrono::seconds{1});
        if (const auto error = transmit(opcode::close, close_payload(code, reason), limit)) {
            finish(false);
            return operation_result(error);
        }
        channel_->close_write();
        const auto error = receive_locked(nullptr, limit, true);
        return operation_result(error == std::errc::operation_canceled && !stop_->load() ? std::error_code{} : error);
    }
}

namespace rainy::networking::websocket::implements {
    // Read at most one frame per pass. A quiet socket must not stall pending sends.
    rain_fn session::poll(message &out, bool &received, core::text::string &pong, std::chrono::milliseconds budget)
        -> std::error_code {
        foundation::concurrency::unique_lock lock(operation_mutex_);
        if (!is_open()) {
            return closed_error();
        }
        const auto remaining = [&]() -> std::size_t {
            const bool compressed_message = fragmented_ ? partial_compressed_ : compression_;
            const auto wire_limit = compressed_message ? compressed_wire_limit() : limit_;
            return partial_.data.size() < wire_limit ? wire_limit - partial_.data.size() : std::size_t{0};
        };
        const bool allow_rsv1 = compression_ && !fragmented_;
        if (!client_frame_ready(pending_, fragmented_, remaining(), allow_rsv1)) {
            if (foundation::io::net::implements::clock::now() >= frame_limit_) {
                return fail(std::make_error_code(std::errc::timed_out), frame_limit_, false);
            }
            char buffer[4096];
            std::error_code ec;
            channel_->set_deadline(after(std::chrono::milliseconds{10}));
            const auto n = channel_->read_some({buffer, sizeof(buffer)}, ec);
            if (ec == std::errc::timed_out) {
                return {};
            }
            if (ec || !n) {
                return fail(ec ? ec : channel_->end_of_input(), after(timeout_), false);
            }
            if (frame_limit_ == (deadline::max)()) {
                frame_limit_ = after(timeout_);
            }
            pending_.append(buffer, n);
            if (!client_frame_ready(pending_, fragmented_, remaining(), allow_rsv1)) {
                return {};
            }
        }
        frame_limit_ = (deadline::max)();
        const auto limit = after((core::algorithm::min)(timeout_, budget));
        channel_->set_deadline(limit);
        frame value;
        if (auto ec = read_frame(*channel_, pending_, value, false, fragmented_, remaining(), allow_rsv1)) {
            return fail(ec, limit, false);
        }
        if (control(value.code)) {
            if (value.code == opcode::pong) {
                pong = value.payload;
            }
            return handle_control(value, limit, false);
        }
        if (!fragmented_) {
            partial_.type = value.code == opcode::text ? message_type::text : message_type::binary;
            partial_.data = utility::move(value.payload);
            partial_compressed_ = value.compressed;
            if (!partial_compressed_ && partial_.data.size() > limit_) {
                return fail(std::make_error_code(std::errc::message_size), limit, false);
            }
        } else {
            partial_.data += value.payload;
        }
        fragmented_ = !value.final;
        if (!fragmented_) {
            if (partial_compressed_) {
                core::text::string decoded;
#if RAINY_HAS_COMPRESSION
                if (const auto error = decoder_.decompress(partial_.data, decoded, limit_)) {
                    return fail(error, limit, false);
                }
#else
                return fail(std::make_error_code(std::errc::protocol_error), limit, false);
#endif
                partial_.data = utility::move(decoded);
                partial_compressed_ = false;
            }
            if (partial_.type == message_type::text && !valid_utf8(partial_.data)) {
                return fail(std::make_error_code(std::errc::illegal_byte_sequence), limit, false);
            }
            out = utility::move(partial_);
            partial_ = {};
            partial_compressed_ = false;
            received = true;
        }
        return {};
    }
}
