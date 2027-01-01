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
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/implements/http2/hpack_decoder.hpp>
#include <rainy/networking/http/implements/http2/hpack_encoder.hpp>
#include <rainy/networking/http/implements/http2/statistics.hpp>
#include <rainy/networking/http/implements/reactor.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <stdexcept>
#if RAINY_USING_WINDOWS
#include <windows.h>
#endif

namespace rainy::networking::http::http2 {
    namespace {
        constexpr auto poll_interval = std::chrono::milliseconds{2};
        constexpr auto idle_timeout = std::chrono::seconds{60};

        bool response_body_allowed(const stream &value) noexcept {
            const auto status = static_cast<unsigned>(value.incoming_response.status());
            return value.method != "HEAD" && status != 204 && status != 205 && status != 304;
        }

        std::error_code closed_error() noexcept {
            return std::make_error_code(std::errc::connection_aborted);
        }
    }

    rain_fn validate_options(const http2_options &options) noexcept -> bool {
        return options.max_frame_size >= default_frame_size && options.max_frame_size <= max_frame_size &&
               options.initial_window_size <= max_stream_id;
    }

    struct connection::state {
        using stream_ptr = core::memory::shared_ptr<stream>;
        using clock = std::chrono::steady_clock;

        struct write_item {
            core::text::string bytes;
            std::uint32_t credit_id{};
            std::uint32_t credit{};
            std::uint32_t end_id{};
        };

        state(const bool client_role, const std::size_t header_size, const std::size_t body_size,
              const std::chrono::milliseconds timeout, const bool preface_received, const bool enable_connect,
              const std::size_t response_limit, http2_options options, statistics *counters) :
            client(client_role), header_limit(header_size),
            body_limit(client_role && body_size == 0 ? (std::numeric_limits<std::size_t>::max)() : body_size),
            response_body_limit(response_limit), request_timeout(timeout), settings(utility::move(options)), stats(counters),
            local_connect(!client_role && enable_connect), expect_preface(!client_role && !preface_received) {
            if (!validate_options(settings)) {
                throw std::invalid_argument("HTTP/2 options are out of range");
            }
        }

#if RAINY_USING_WINDOWS
        // Owned by run(), borrowed by producers only under mutex. A server session
        // shares its reactor's event, a dedicated driver has its own auto-reset event.
        HANDLE wake{};

        struct driver_wake {
            state &owner;
            foundation::io::net::implements::deadline_stream &wire;
            HANDLE owned{};

            driver_wake(state &connection_state, foundation::io::net::implements::deadline_stream &stream) :
                owner(connection_state), wire(stream) {
                auto event = implements::reactor::current_wake();
                if (!implements::reactor::active()) {
                    owned = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                    event = owned;
                }
                if (event && wire.notify_readable(event)) {
                    foundation::concurrency::unique_lock lock(owner.mutex);
                    owner.wake = event;
                }
            }

            driver_wake(const driver_wake &) = delete;
            driver_wake &operator=(const driver_wake &) = delete;

            ~driver_wake() {
                foundation::concurrency::unique_lock lock(owner.mutex);
                if (owner.wake) {
                    static_cast<void>(wire.notify_readable(nullptr));
                    owner.wake = nullptr;
                }
                if (owned) {
                    CloseHandle(owned);
                }
            }
        };
#endif

        rain_fn notify_driver() noexcept -> void {
            changed.notify_all();
#if RAINY_USING_WINDOWS
            if (wake) {
                SetEvent(wake);
            }
#endif
        }

        rain_fn open_stream(stream &item) noexcept -> void {
            item.state = stream_state::open;
            item.send_window = peer_initial_window;
            item.receive_window = awaiting_settings_ack ? default_window_size : settings.initial_window_size;
            if (stats) {
                foundation::concurrency::unique_lock lock(stats->mutex);
                item.active_counted = true;
                ++stats->counts.active_streams;
            }
        }

        template <typename Fx>
        rain_fn wait_input(stream &item, foundation::concurrency::unique_lock<foundation::concurrency::mutex> &lock, Fx ready)
            -> bool {
#if RAINY_USING_WINDOWS
            // A fiber releases the mutex while suspended. Bind the non-owning event
            // only for this wait and withdraw it under the same mutex on resumption.
            struct registration {
                stream &target;

                ~registration() {
                    target.reader_wake = nullptr;
                }
            } registered{item};
            item.reader_wake = implements::reactor::current_wake();
#endif
            return implements::wait_ready(lock, changed, item.limit, ready);
        }

        static rain_fn wake_reader(stream &item) noexcept -> void {
#if RAINY_USING_WINDOWS
            if (item.reader_wake) {
                SetEvent(item.reader_wake);
            }
#else
            static_cast<void>(item);
#endif
        }

        rain_fn finish_stream(stream &item, const bool aborted = false) noexcept -> void {
            wake_reader(item);
            if (aborted) {
                item.state = stream_state::closed;
                item.end_pending = false;
            }
            if (!item.active_counted || item.state != stream_state::closed || item.end_pending) {
                return;
            }

            foundation::concurrency::unique_lock lock(stats->mutex);
            item.active_counted = false;
            --stats->counts.active_streams;
            if (aborted || item.error || item.input_error) {
                ++stats->counts.failed_streams;
            } else {
                ++stats->counts.completed_streams;
            }
        }

        rain_fn close_local(stream &item) noexcept -> void {
            item.close_local();
            if (stats) {
                // Keep the stream until the last DATA or header fragment actually reaches the wire.
                outgoing.back().end_id = item.id;
                item.end_pending = true;
            }
        }

        void queue(const frame_type type, const unsigned flags, const std::uint32_t id, const core::text::string_view data = {}) {
            outgoing.push_back({encode_frame(type, flags, id, data)}); // NOLINT
        }

        void update_window(const std::uint32_t id, const std::uint32_t increment) {
            if (increment == 0) {
                return;
            }
            core::text::string payload;
            append_uint32(payload, increment);
            outgoing.push_back({encode_frame(frame_type::window_update, 0, id, payload), id, increment}); // NOLINT
        }

        void send_goaway(error_code code) {
            if (goaway_sent && code == error_code::no_error) {
                return;
            }
            goaway_sent = true;
            closing.store(true);
            core::text::string payload;
            append_uint32(payload, last_processed);
            append_uint32(payload, static_cast<std::uint32_t>(code));
            queue(frame_type::goaway, 0, 0, payload);
        }

        rain_fn start() -> void {
            if (client) {
                outgoing.push_back({connection_preface}); // NOLINT
            }
            core::text::string data;
            if (client) {
                data.append("\x00\x02", 2);
                append_uint32(data, 0);
            }
            if (settings.header_table_size != 4096) {
                data.append("\x00\x01", 2);
                append_uint32(data, settings.header_table_size);
            }
            data.append("\x00\x03", 2);
            append_uint32(data, settings.max_concurrent_streams);
            if (settings.initial_window_size != default_window_size) {
                data.append("\x00\x04", 2);
                append_uint32(data, settings.initial_window_size);
            }
            if (settings.max_frame_size != default_frame_size) {
                data.append("\x00\x05", 2);
                append_uint32(data, settings.max_frame_size);
            }
            if (header_limit <= 0xffffffffu) {
                data.append("\x00\x06", 2);
                append_uint32(data, static_cast<std::uint32_t>(header_limit));
            }
            if (local_connect && tls_active) {
                data += static_cast<char>(0);
                data += static_cast<char>(settings_enable_connect_protocol);
                append_uint32(data, 1);
            }
            queue(frame_type::settings, 0, 0, data);
        }

        stream_ptr find(const std::uint32_t id) const {
            for (const auto &item: streams) {
                if (item->id == id) {
                    return item;
                }
            }
            return {};
        }

        bool idle_stream(const std::uint32_t id) const noexcept {
            if (client) {
                return (id & 1u) == 0 || id > highest_local;
            }
            return (id & 1u) == 0 || id > highest_remote;
        }

        rain_fn reset(stream &value, error_code code, const std::error_code error) -> void {
            if (value.id != 0 && value.state != stream_state::closed && (!client || value.headers_sent)) {
                core::text::string body;
                append_uint32(body, static_cast<std::uint32_t>(code));
                queue(frame_type::rst_stream, 0, value.id, body);
            }
            if (!value.tunnel_protocol.empty()) {
                value.error = std::make_error_code(std::errc::connection_aborted);
                value.tunnel_input.clear();
                value.tunnel_offset = 0;
            }
            if (!value.completed) {
                value.error = error;
                value.completed = true;
            }
            finish_stream(value, true);
            notify_driver();
        }

        void reject_stream(const std::uint32_t id, error_code code) {
            core::text::string payload;
            append_uint32(payload, static_cast<std::uint32_t>(code));
            queue(frame_type::rst_stream, 0, id, payload);
        }

        rain_fn terminate(const std::error_code reason) noexcept -> void {
            foundation::concurrency::unique_lock lock(mutex);
            closed_error_ = reason ? reason : closed_error();
            closing.store(true);
            finished.store(true);
            for (const auto &item: streams) {
                if (!item->completed) {
                    item->error = closed_error_;
                    item->completed = true;
                }
                if (!item->tunnel_protocol.empty() && (!item->tunnel_accepted || item->state != stream_state::closed)) {
                    item->error = std::make_error_code(std::errc::connection_aborted);
                }
                finish_stream(*item, true);
            }
            changed.notify_all();
        }

        rain_fn prune() -> void {
            for (auto it = streams.begin(); it != streams.end();) {
                if (const auto &item = *it; item->state == stream_state::closed && !item->handling && !item->end_pending) {
                    it = streams.erase(it);
                } else {
                    ++it;
                }
            }
        }

        rain_fn activate() -> void {
            if (!peer_settings || closing.load()) {
                return;
            }
            std::size_t active = 0;
            for (const auto &item: streams) {
                if (item->id && item->state != stream_state::closed) {
                    ++active;
                }
            }
            for (const auto &item: streams) {
                // The advertised limit constrains the peer, not our own requests.
                if (active >= peer_stream_limit || active >= http2_options{}.max_concurrent_streams) {
                    break;
                }
                if (item->id || item->state == stream_state::closed) {
                    continue;
                }
                if (highest_local == max_stream_id) {
                    send_goaway(error_code::no_error);
                    break;
                }
                highest_local = highest_local == 0 ? 1 : highest_local + 2;
                item->id = highest_local;
                open_stream(*item);
                ++active;
            }
        }

        rain_fn split_headers(stream &item) -> void {
            std::size_t budget = peer_header_limit;
            for (const auto &[name, value]: item.outgoing_headers) {
                if (budget < 32 || name.size() > budget - 32 || value.size() > budget - 32 - name.size()) {
                    if (client && !item.headers_sent) {
                        item.completed = true;
                        item.error = std::make_error_code(std::errc::message_size);
                        finish_stream(item, true);
                        changed.notify_all();
                    } else {
                        reset(item, error_code::enhance_your_calm, std::make_error_code(std::errc::message_size));
                    }
                    return;
                }
                budget -= name.size() + value.size() + 32;
            }
            const auto block = encoder.encode(item.outgoing_headers);
            const auto view = core::text::string_view{block};
            const bool empty_end = !item.outgoing_source && item.outgoing_body.empty() && (item.tunnel_protocol.empty() ||
                                    (!client && !item.tunnel_accepted));
            std::size_t offset = 0;
            do {
                const auto chunk = view.substr(offset, peer_frame_size);
                const bool first = offset == 0;
                offset += chunk.size();
                unsigned flags = offset == block.size() ? end_headers : 0;
                if (first && empty_end) {
                    flags |= end_stream;
                }
                queue(first ? frame_type::headers : frame_type::continuation, flags, item.id, chunk);
            } while (offset != block.size());
            item.headers_sent = true;
            if (empty_end) {
                close_local(item);
            }
        }

        rain_fn produce() -> void {
            const auto now = clock::now();
            for (const auto &item: streams) {
                if (item->state != stream_state::closed && (item->cancelled || now >= item->limit)) {
                    reset(*item, error_code::cancel, std::make_error_code(std::errc::timed_out));
                }
            }
            if (client) {
                activate();
            }
            if (!outgoing.empty()) {
                prune();
                return;
            }
            for (const auto &item: streams) {
                if (!item->outgoing_ready || !item->can_send()) {
                    continue;
                }
                if (!item->headers_sent) {
                    split_headers(*item);
                    continue;
                }
                if (!item->tunnel_protocol.empty() || send_window <= 0 || item->send_window <= 0) {
                    continue;
                }
                const auto credit = (core::algorithm::min) (send_window, item->send_window);
                const auto length =
                    (core::algorithm::min) (static_cast<std::size_t>(credit), static_cast<std::size_t>(peer_frame_size));
                core::text::string block;
                core::text::string_view chunk;
                bool last;
                if (item->outgoing_source) {
                    auto error = implements::pull_body(item->outgoing_source, block, length);
                    if (!error && !client && response_body_limit && block.size() > response_body_limit - item->written) {
                        error = std::make_error_code(std::errc::message_size);
                    }
                    if (error) {
                        reset(*item, error_code::internal_error, error);
                        continue;
                    }
                    last = block.empty();
                    chunk = block;
                } else {
                    chunk = core::text::string_view{item->outgoing_body}.substr(item->written, length);
                    last = chunk.size() == item->outgoing_body.size() - item->written;
                }
                item->written += chunk.size();
                queue(frame_type::data, last ? end_stream : 0, item->id, chunk);
                item->send_window -= static_cast<std::int64_t>(chunk.size());
                send_window -= static_cast<std::int64_t>(chunk.size());
                if (last) {
                    item->outgoing_source = nullptr;
                    close_local(*item);
                }
            }
            prune();
        }

        rain_fn apply_settings(const frame &value) -> error_code {
            if (value.header.flags & ack) {
                if (!awaiting_settings_ack) {
                    return error_code::protocol_error;
                }
                awaiting_settings_ack = false;
                // A client may have sent requests using the protocol defaults before seeing our SETTINGS.
                decoder.table_size_limit(settings.header_table_size);
                const auto delta = static_cast<std::int64_t>(settings.initial_window_size) - default_window_size;
                for (const auto &item: streams) {
                    if (item->id && item->can_receive()) {
                        item->receive_window += delta;
                    }
                }
                return error_code::no_error;
            }
            const auto payload = core::text::string_view{value.payload};
            for (std::size_t offset = 0; offset != payload.size(); offset += 6) {
                const auto id = (static_cast<unsigned>(static_cast<unsigned char>(payload[offset])) << 8) |
                                static_cast<unsigned char>(payload[offset + 1]);
                const auto number = read_uint32(payload.substr(offset + 2, 4));
                switch (id) {
                    case 1:
                        encoder.peer_table_size(number);
                        break;
                    case 2:
                        if (number > 1 || (client && number != 0)) {
                            return error_code::protocol_error;
                        }
                        break;
                    case 3:
                        peer_stream_limit = number;
                        break;
                    case 4: {
                        if (number > max_stream_id) {
                            return error_code::flow_control_error;
                        }
                        const auto delta = static_cast<std::int64_t>(number) - static_cast<std::int64_t>(peer_initial_window);
                        for (const auto &item: streams) {
                            if (item->id && item->state != stream_state::closed) {
                                item->send_window += delta;
                                if (item->send_window > max_stream_id) {
                                    return error_code::flow_control_error;
                                }
                            }
                        }
                        peer_initial_window = number;
                        break;
                    }
                    case 5:
                        if (number < default_frame_size || number > max_frame_size) {
                            return error_code::protocol_error;
                        }
                        peer_frame_size = number;
                        break;
                    case 6:
                        peer_header_limit = number;
                        break;
                    case settings_enable_connect_protocol:
                        if (number > 1 || (peer_connect && number == 0)) {
                            return error_code::protocol_error;
                        }
                        peer_connect = number == 1;
                        break;
                    default:
                        break;
                }
            }
            peer_settings = true;
            changed.notify_all();
            queue(frame_type::settings, ack, 0);
            return error_code::no_error;
        }

        error_code window_update(const frame &value) {
            const auto id = value.header.stream_id;
            const auto increment = read_uint32(value.payload) & max_stream_id;
            if (id == 0) {
                if (increment == 0) {
                    return error_code::protocol_error;
                }
                if (send_window > max_stream_id - increment) {
                    return error_code::flow_control_error;
                }
                send_window += increment;
                changed.notify_all();
                return error_code::no_error;
            }
            if (idle_stream(id)) {
                return error_code::protocol_error;
            }
            const auto target = find(id);
            if (!target || target->state == stream_state::closed) {
                return error_code::no_error;
            }
            if (increment == 0 || target->send_window > max_stream_id - increment) {
                reset(*target, increment == 0 ? error_code::protocol_error : error_code::flow_control_error,
                      std::make_error_code(std::errc::protocol_error));
            } else {
                target->send_window += increment;
                changed.notify_all();
            }
            return error_code::no_error;
        }

        std::error_code next_body(stream &item, core::text::string &bytes, std::size_t maximum) {
            foundation::concurrency::unique_lock lock(mutex);
            const auto ready = [&] { return item.input_error || item.error || !item.incoming_body.empty() || !item.can_receive(); };
            if (!wait_input(item, lock, ready)) {
                auto error = std::make_error_code(std::errc::timed_out);
                reset(item, error_code::cancel, error);
                return error;
            }
            if (item.input_error || item.error) {
                return item.input_error ? item.input_error : item.error;
            }
            const auto count = (core::algorithm::min)(maximum, item.incoming_body.size());
            bytes = item.incoming_body.substr(0, count);
            item.incoming_body.erase(0, count);
            if (item.can_receive()) {
                update_window(item.id, static_cast<std::uint32_t>(count));
                notify_driver();
            }
            return {};
        }

        rain_fn complete_inbound(stream &target) -> void {
            target.close_remote();
            if (!target.tunnel_protocol.empty()) {
                finish_stream(target);
                changed.notify_all();
                return;
            }
            if (target.streamed_input) {
                const bool valid_length = client
                    ? valid_content_length(target.incoming_response.headers(), target.received_body, response_body_allowed(target))
                    : !target.expected_request_body || *target.expected_request_body == target.received_body;
                if (!target.input_error && !valid_length) {
                    target.input_error = std::make_error_code(std::errc::protocol_error);
                    if (target.state == stream_state::closed) {
                        reject_stream(target.id, error_code::protocol_error);
                    } else {
                        reset(target, error_code::protocol_error, target.input_error);
                    }
                }
                if (client) {
                    target.completed = true;
                    if (target.can_send()) {
                        reset(target, error_code::cancel, {});
                    }
                }
                finish_stream(target);
                changed.notify_all();
                return;
            }
            if (client) {
                if (!valid_content_length(target.incoming_response.headers(), target.incoming_body.size(),
                                          response_body_allowed(target))) {
                    target.error = std::make_error_code(std::errc::protocol_error);
                    if (target.can_send()) {
                        reset(target, error_code::protocol_error, target.error);
                    } else {
                        reject_stream(target.id, error_code::protocol_error);
                    }
                } else {
                    target.incoming_response.body(target.incoming_body);
                }
                target.completed = true;
                if (target.can_send()) {
                    reset(target, error_code::cancel, {});
                }
            } else if (!valid_content_length(target.incoming_request.headers(), target.incoming_body.size(), true)) {
                reset(target, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
            } else {
                target.incoming_request.body(target.incoming_body);
                target.incoming_body.clear();
                target.request_ready = true;
            }
            finish_stream(target);
            changed.notify_all();
        }

        rain_fn finish_headers(const std::uint32_t id) -> error_code {
            header_fields fields;
            const auto result = decoder.decode(header_block, fields, header_limit);
            header_block.clear();
            continuation_id = 0;
            if (result == hpack_result::compression_error) {
                return error_code::compression_error;
            }
            const auto item = find(id);
            if (!item) {
                reject_stream(id, goaway_sent ? error_code::refused_stream : error_code::stream_closed);
                return error_code::no_error;
            }
            if (!item->can_receive()) {
                reject_stream(id, error_code::stream_closed);
                return error_code::no_error;
            }
            if (result == hpack_result::header_list_too_large) {
                reset(*item, error_code::enhance_your_calm, std::make_error_code(std::errc::message_size));
                return error_code::no_error;
            }
            if (item->received_headers) {
                if (!item->tunnel_protocol.empty() || !header_ends_stream || item->received_trailers || !valid_trailers(fields)) {
                    reset(*item, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
                    return error_code::no_error;
                }
                item->received_trailers = true;
            } else if (client) {
                if (!decode_response_fields(fields, item->incoming_response)) {
                    reset(*item, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
                    return error_code::no_error;
                }
                if (item->incoming_response.status() == http_code::switching_protocols) {
                    const auto error = item->tunnel_protocol.empty() ? std::errc::operation_not_supported : std::errc::protocol_error;
                    reset(*item, error_code::protocol_error, std::make_error_code(error));
                    return error_code::no_error;
                }
                if (static_cast<unsigned>(item->incoming_response.status()) < 200) {
                    if (header_ends_stream) {
                        reset(*item, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
                    }
                    return error_code::no_error;
                }
                item->received_headers = true;
                if (!item->tunnel_protocol.empty()) {
                    item->tunnel_accepted = static_cast<unsigned>(item->incoming_response.status()) < 300;
                    if (item->tunnel_accepted) {
                        item->limit = (implements::deadline::max)();
                    }
                    changed.notify_all();
                } else if (item->streamed_input) {
                    wake_reader(*item);
                    changed.notify_all();
                } else if (!header_ends_stream && response_body_allowed(*item)) {
                    for (const auto &field: item->incoming_response.headers()) {
                        std::size_t length{};
                        if (field.name == "content-length" && implements::parse_decimal(field.value, length)) {
                            implements::reserve_body_hint(item->incoming_body, length, body_limit);
                            break;
                        }
                    }
                }
            } else {
                if (!decode_request_fields(fields, item->incoming_request, &item->tunnel_protocol)) {
                    reset(*item, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
                    return error_code::no_error;
                }
                item->received_headers = true;
                if (!item->tunnel_protocol.empty()) {
                    if (!local_connect || !tls_active || item->incoming_request.target().scheme() != "https") {
                        reset(*item, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
                        return error_code::no_error;
                    }
                    if (!on_connect || item->tunnel_protocol != "websocket") {
                        encode_response_fields(response{http_code::not_implemented}, item->outgoing_headers);
                        item->outgoing_ready = true;
                    } else {
                        item->request_ready = true;
                        changed.notify_all();
                    }
                } else {
                    std::size_t expected = 0;
                    const auto length = item->incoming_request.header("content-length");
                    if ((!length.empty() && (!implements::parse_decimal(length, expected) || expected > body_limit)) ||
                        (header_ends_stream && expected != 0)) {
                        reset(*item, error_code::cancel, std::make_error_code(std::errc::message_size));
                        return error_code::no_error;
                    }
                    if (!length.empty()) {
                        item->expected_request_body = expected;
                    }
                    item->streamed_input = true;
                    const auto expect = item->incoming_request.header("expect");
                    if (!expect.empty() && !implements::ascii_iequals(expect, "100-continue")) {
                        encode_response_fields(response{http_code::expectation_failed}, item->outgoing_headers);
                        item->outgoing_ready = true;
                        item->discard_input = true;
                    } else {
                        if (!expect.empty() && !header_ends_stream && (length.empty() || expected != 0)) {
                            header_fields interim;
                            encode_response_fields(response{http_code::continue_}, interim);
                            queue(frame_type::headers, end_headers, id, encoder.encode(interim));
                        }
                        item->request_ready = true;
                    }
                    changed.notify_all();
                }
            }
            if (header_ends_stream) {
                complete_inbound(*item);
            } else if (settings.initial_window_size == 0) {
                // With no initial credit the peer must wait until we accept its headers.
                update_window(id, implements::body_block_size);
            }
            return error_code::no_error;
        }

        rain_fn read_headers(const frame &value) -> error_code {
            const auto id = value.header.stream_id;
            core::text::string_view fragment;
            if (!field_fragment(value, fragment)) {
                return error_code::protocol_error;
            }
            if (value.header.type == frame_type::headers) {
                if (!find(id) && idle_stream(id)) {
                    if (client || (id & 1u) == 0) {
                        return error_code::protocol_error;
                    }
                    if (!goaway_sent) {
                        highest_remote = id;
                        std::size_t active = 0;
                        for (const auto &item: streams) {
                            if (item->state != stream_state::closed) {
                                ++active;
                            }
                        }
                        if (active < settings.max_concurrent_streams) {
                            auto item = core::memory::make_shared<stream>();
                            last_processed = id;
                            item->id = id;
                            item->limit = foundation::io::net::implements::after(request_timeout);
                            streams.push_back(item);
                            open_stream(*item);
                        } else {
                            refused_header = true;
                        }
                    }
                }
                header_ends_stream = (value.header.flags & end_stream) != 0;
            }
            if (fragment.size() > (1024u * 1024u) - header_block.size()) {
                return error_code::enhance_your_calm;
            }
            if (!fragment.empty()) {
                header_block.append(fragment.data(), fragment.size());
            }
            if (value.header.flags & end_headers) {
                if (refused_header) {
                    refused_header = false;
                    header_fields discarded;
                    const auto result = decoder.decode(header_block, discarded, 0);
                    header_block.clear();
                    continuation_id = 0;
                    if (result == hpack_result::compression_error) {
                        return error_code::compression_error;
                    }
                    reject_stream(id, error_code::refused_stream);
                    return error_code::no_error;
                }
                return finish_headers(id);
            }
            continuation_id = id;
            return error_code::no_error;
        }

        rain_fn read_data(const frame &value) -> error_code {
            const auto id = value.header.stream_id;
            const auto cost = value.header.length;
            if (cost > receive_window) {
                return error_code::flow_control_error;
            }
            receive_window -= cost;
            if (idle_stream(id)) {
                return error_code::protocol_error;
            }
            const auto item = find(id);
            if (!item || !item->can_receive()) {
                update_window(0, cost);
                reject_stream(id, error_code::stream_closed);
                return error_code::no_error;
            }
            if (cost != 0 && cost > item->receive_window) {
                update_window(0, cost);
                reset(*item, error_code::flow_control_error, std::make_error_code(std::errc::protocol_error));
                return error_code::no_error;
            }
            item->receive_window -= cost;
            core::text::string_view data;
            if (!field_fragment(value, data)) {
                return error_code::protocol_error;
            }
            update_window(0, cost);
            if (!item->received_headers || (client && !response_body_allowed(*item) && !data.empty())) {
                reset(*item, error_code::protocol_error, std::make_error_code(std::errc::protocol_error));
                return error_code::no_error;
            }
            if (!item->tunnel_protocol.empty()) {
                if (item->tunnel_offset != 0) {
                    item->tunnel_input.erase(0, item->tunnel_offset);
                    item->tunnel_offset = 0;
                }
                if (!data.empty()) {
                    item->tunnel_input.append(data.data(), data.size());
                }
                if (value.header.flags & end_stream) {
                    complete_inbound(*item);
                } else {
                    update_window(id, cost - static_cast<std::uint32_t>(data.size()));
                }
                changed.notify_all();
                return error_code::no_error;
            }
            if (item->streamed_input) {
                if (!item->input_error && data.size() > body_limit - item->received_body) {
                    item->input_error = std::make_error_code(std::errc::message_size);
                    if (client || item->headers_sent || item->discard_input) {
                        reset(*item, error_code::cancel, item->input_error);
                    } else {
                        item->discard_input = true;
                    }
                }
                if (!item->input_error) {
                    item->received_body += data.size();
                    if (!item->discard_input && !data.empty()) {
                        item->incoming_body.append(data.data(), data.size());
                    }
                }
                if (item->state != stream_state::closed) {
                    if (value.header.flags & end_stream) {
                        complete_inbound(*item);
                    } else {
                        update_window(id, item->discard_input ? cost : cost - static_cast<std::uint32_t>(data.size()));
                        wake_reader(*item);
                    }
                }
                changed.notify_all();
                return error_code::no_error;
            }
            if (const auto error = implements::append_body(item->incoming_body, data, body_limit)) {
                reset(*item, error_code::cancel, error);
                return error_code::no_error;
            }
            if (value.header.flags & end_stream) {
                complete_inbound(*item);
            } else {
                update_window(id, cost);
            }
            return error_code::no_error;
        }

        rain_fn consume(const frame &value) -> error_code {
            const auto &header = value.header;
            if (const auto error = validate_frame(header); error != error_code::no_error) {
                return error;
            }
            if (!peer_settings && (header.type != frame_type::settings || (header.flags & ack))) {
                return error_code::protocol_error;
            }
            if (continuation_id != 0 ? header.type != frame_type::continuation || header.stream_id != continuation_id
                                     : header.type == frame_type::continuation) {
                return error_code::protocol_error;
            }
            switch (header.type) {
                case frame_type::settings:
                    return apply_settings(value);
                case frame_type::headers:
                case frame_type::continuation:
                    return read_headers(value);
                case frame_type::data:
                    return read_data(value);
                case frame_type::window_update:
                    return window_update(value);
                case frame_type::ping:
                    if (!(header.flags & ack)) {
                        queue(frame_type::ping, ack, 0, value.payload);
                    }
                    return error_code::no_error;
                case frame_type::rst_stream: {
                    if (idle_stream(header.stream_id)) {
                        return error_code::protocol_error;
                    }
                    if (const auto target = find(header.stream_id); target && target->state != stream_state::closed) {
                        if (!target->completed) {
                            const auto reason =
                                target->tunnel_protocol.empty() ? std::errc::connection_reset : std::errc::connection_aborted;
                            target->error = std::make_error_code(reason);
                            target->completed = true;
                            changed.notify_all();
                        }
                        finish_stream(*target, true);
                    }
                    return error_code::no_error;
                }
                case frame_type::goaway: {
                    const auto last = read_uint32(value.payload) & max_stream_id;
                    closing.store(true);
                    for (const auto &item: streams) {
                        if (client && (!item->id || item->id > last)) {
                            if (!item->completed) {
                                item->error = closed_error();
                                item->completed = true;
                            }
                            finish_stream(*item, true);
                        }
                    }
                    changed.notify_all();
                    return error_code::no_error;
                }
                case frame_type::push_promise:
                    return error_code::protocol_error;
                default:
                    return error_code::no_error;
            }
        }

        rain_fn consume_bytes(core::text::string &bytes) -> error_code {
            if (expect_preface) {
                constexpr auto preface_size = sizeof(connection_preface) - 1;
                if (const auto size = (core::algorithm::min) (bytes.size(), preface_size);
                    core::text::string_view{bytes}.substr(0, size) != core::text::string_view{connection_preface, size}) {
                    return error_code::protocol_error;
                }
                if (bytes.size() < preface_size) {
                    return error_code::no_error;
                }
                bytes.erase(0, preface_size);
                expect_preface = false;
            }
            while (bytes.size() >= 9) {
                frame value;
                decode_frame_header(bytes, value.header);
                if (value.header.length > settings.max_frame_size) {
                    return error_code::frame_size_error;
                }
                if (bytes.size() - 9 < value.header.length) {
                    break;
                }
                value.payload = bytes.substr(9, value.header.length);
                if (const auto error = consume(value); error != error_code::no_error) {
                    return error;
                }
                bytes.erase(0, 9 + value.header.length);
            }
            return error_code::no_error;
        }

        rain_fn write_one(foundation::io::net::implements::deadline_stream &wire, std::error_code &error,
                          const implements::deadline maximum = (implements::deadline::max)()) -> bool {
            write_item item;
            implements::deadline limit;
            {
                foundation::concurrency::unique_lock lock(mutex);
                if (outgoing.empty()) {
                    return false;
                }
                item = utility::move(outgoing.front());
                outgoing.erase(outgoing.begin());
                limit = (core::algorithm::min) (foundation::io::net::implements::after(request_timeout), maximum);
            }
            wire.set_deadline(limit);
            const auto sent = foundation::io::write(wire, foundation::io::const_buffer{item.bytes.data(), item.bytes.size()}, error);
            if (stats && sent != 0) {
                foundation::concurrency::unique_lock lock(stats->mutex);
                stats->counts.bytes_sent += sent;
            }
            if (!error && sent != item.bytes.size()) {
                error = std::make_error_code(std::errc::io_error);
            }
            if (error) {
                return false;
            }
            if (item.credit || item.end_id) {
                foundation::concurrency::unique_lock lock(mutex);
                if (item.end_id) {
                    if (const auto target = find(item.end_id)) {
                        target->end_pending = false;
                        finish_stream(*target);
                    }
                } else if (item.credit_id == 0) {
                    receive_window += item.credit;
                } else if (const auto target = find(item.credit_id)) {
                    target->receive_window += item.credit;
                }
            }
            return true;
        }

        const bool client;
        const std::size_t header_limit;
        const std::size_t body_limit;
        const std::size_t response_body_limit;
        const std::chrono::milliseconds request_timeout;
        const http2_options settings;
        statistics *const stats;
        mutable foundation::concurrency::mutex mutex;
        foundation::concurrency::condition_variable changed;
        core::collections::vector<stream_ptr> streams;
        core::collections::vector<write_item> outgoing;
        core::concurrency::atomic<bool> closing{false};
        core::concurrency::atomic<bool> finished{false};
        bool stop_requested{false};
        bool peer_settings{false};
        bool peer_connect{false};
        bool tls_active{false};
        connect_handler on_connect;
        const bool local_connect;
        bool awaiting_settings_ack{true};
        bool expect_preface;
        bool goaway_sent{false};
        bool header_ends_stream{false};
        bool refused_header{false};
        std::uint32_t highest_local{0};
        std::uint32_t highest_remote{0};
        std::uint32_t last_processed{0};
        std::uint32_t continuation_id{0};
        std::uint32_t peer_initial_window{default_window_size};
        std::uint32_t peer_stream_limit{max_stream_id};
        std::uint32_t peer_frame_size{default_frame_size};
        std::uint32_t peer_header_limit{0xffffffffu};
        std::int64_t send_window{default_window_size};
        std::int64_t receive_window{default_window_size};
        core::text::string header_block;
        hpack_encoder encoder;
        hpack_decoder decoder;
        std::error_code closed_error_;
    };

    connection::connection(bool client, std::size_t header_limit, std::size_t body_limit, std::chrono::milliseconds request_timeout,
                           bool preface_received, bool enable_connect, std::size_t response_limit, http2_options options,
                           statistics *counters) :
        state_(core::memory::make_nebula<state>(client, header_limit, body_limit, request_timeout, preface_received, enable_connect,
                                                response_limit, utility::move(options), counters)) {
    }

    connection::~connection() = default;

    bool connection::can_accept() const noexcept {
        return !state_->closing.load();
    }

    bool connection::closed() const noexcept {
        return state_->finished.load();
    }

    bool connection::close_if_idle() {
        foundation::concurrency::unique_lock lock(state_->mutex);
        for (const auto &item: state_->streams) {
            if (item->state != stream_state::closed) {
                return false;
            }
        }
        state_->closing.store(true);
        state_->stop_requested = true;
        state_->notify_driver();
        return true;
    }

    void connection::stop() noexcept {
        foundation::concurrency::unique_lock lock(state_->mutex);
        state_->closing.store(true);
        state_->stop_requested = true;
        state_->notify_driver();
    }

    rain_fn connection::fail_start(std::error_code error) noexcept -> void {
        // No driver entered run(), so there is no later shutdown pass.
        state_->terminate(error);
    }

    result connection::send(const request &message, const implements::deadline limit) {
        return send_body(message, nullptr, limit);
    }

    result connection::send(const request &message, implements::select_body_sink &select, implements::deadline limit) {
        return send_body(message, &select, limit);
    }

    rain_fn connection::send_body(const request &message, implements::select_body_sink *select, const implements::deadline limit)
        -> result {
        const auto item = core::memory::make_shared<stream>();
        if (!encode_request_fields(message, item->outgoing_headers)) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        const bool upload = implements::body_access::upload(message);
        if (upload && (message.version() == http_version::http_1_0 || !message.header("content-length").empty() ||
                       !message.header("transfer-encoding").empty())) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        item->limit = limit;
        item->streamed_input = select != nullptr;
        item->outgoing_body = message.body();
        if (!upload && !item->outgoing_body.empty() && message.header("content-length").empty()) {
            item->outgoing_headers.push_back({"content-length", implements::decimal_string(item->outgoing_body.size())});
        }
        item->method = message.method();
        item->outgoing_ready = true;
        foundation::concurrency::unique_lock lock(state_->mutex);
        if (state_->closing.load()) {
            return state_->closed_error_ ? state_->closed_error_ : closed_error();
        }
        if (upload) {
            auto source = implements::body_access::take(message);
            if (!source) {
                return std::make_error_code(std::errc::protocol_not_supported);
            }
            item->outgoing_source.swap(source);
        }
        state_->streams.push_back(item);
        state_->notify_driver();
        const auto done = [&] { return item->completed || (select && item->received_headers); };
        if (!state_->wait_input(*item, lock, done)) {
            item->cancelled = true;
            state_->notify_driver();
            return std::make_error_code(std::errc::timed_out);
        }
        if (item->error) {
            return item->error;
        }
        if (select) {
            lock.unlock();
            auto *sink = (*select)(item->incoming_response);
            core::text::string bytes;
            while (true) {
                if (const auto error = state_->next_body(*item, bytes, implements::body_block_size)) {
                    return error;
                }
                if (bytes.empty()) {
                    break;
                }
                if (sink) {
                    if (const auto error = implements::push_body(*sink, bytes)) {
                        lock.lock();
                        state_->reset(*item, error_code::cancel, error);
                        return error;
                    }
                }
            }
        }
        return utility::move(item->incoming_response);
    }

    rain_fn connection::run(foundation::io::net::implements::deadline_stream &wire, const core::concurrency::atomic<bool> *shutdown,
                            const std::chrono::milliseconds grace) noexcept -> std::error_code {
        std::error_code error;
        auto &s = *state_;
        if (s.stats) {
            foundation::concurrency::unique_lock lock(s.stats->mutex);
            ++s.stats->counts.active_connections;
            if (!s.client && !s.expect_preface) {
                s.stats->counts.bytes_received += sizeof(connection_preface) - 1;
            }
        }
        try {
#if RAINY_USING_WINDOWS
            state::driver_wake wake(s, wire);
#endif
            auto shutdown_limit = (implements::deadline::max)();
            auto idle_limit = state::clock::now() + idle_timeout;
            const auto settings_limit = foundation::io::net::implements::after(s.request_timeout);
            core::text::string pending;
            {
                foundation::concurrency::unique_lock lock(s.mutex);
                s.tls_active = wire.encrypted();
                s.start();
            }
            while (!error) {
                {
                    foundation::concurrency::unique_lock lock(s.mutex);
                    const auto now = state::clock::now();
                    if ((shutdown && shutdown->load()) || s.stop_requested) {
                        if (!s.goaway_sent) {
                            s.send_goaway(error_code::no_error);
                            shutdown_limit = foundation::io::net::implements::after(grace);
                        }
                    }
                    if ((!s.peer_settings || s.awaiting_settings_ack) && now >= settings_limit) {
                        s.outgoing.clear();
                        s.send_goaway(error_code::settings_timeout);
                        error = std::make_error_code(std::errc::timed_out);
                    }
                    if (!error) {
                        s.produce();
                    }
                    if (!s.streams.empty()) {
                        idle_limit = now + idle_timeout;
                    }
                    if (!s.closing.load() && s.streams.empty() && now >= idle_limit) {
                        s.send_goaway(error_code::no_error);
                    }
                    if (now >= shutdown_limit) {
                        error = std::make_error_code(std::errc::timed_out);
                        break;
                    }
                    if (s.closing.load() && s.outgoing.empty() && (s.streams.empty() || s.stop_requested)) {
                        break;
                    }
                }
                std::error_code write_error;
                const bool wrote = s.write_one(wire, write_error, shutdown_limit);
                if (write_error || error) {
                    if (write_error) {
                        error = write_error;
                    }
                    break;
                }

                if (wire.readable()) {
                    char bytes[default_frame_size];
                    wire.set_deadline(foundation::io::net::implements::after(poll_interval));
                    const auto count = wire.read_some(foundation::io::mutable_buffer{bytes, sizeof(bytes)}, error);
                    if (count != 0 && s.stats) {
                        foundation::concurrency::unique_lock lock(s.stats->mutex);
                        s.stats->counts.bytes_received += count;
                    }
                    if (error == std::errc::timed_out) {
                        error.clear();
                        continue;
                    }
                    if (error || count == 0) {
                        break;
                    }
                    pending.append(bytes, count);
                    error_code protocol_error;
                    {
                        foundation::concurrency::unique_lock lock(s.mutex);
                        protocol_error = s.consume_bytes(pending);
                        if (protocol_error != error_code::no_error) {
                            s.outgoing.clear();
                            s.send_goaway(protocol_error);
                        }
                    }
                    if (protocol_error != error_code::no_error) {
                        std::error_code ignored;
                        s.write_one(wire, ignored);
                        error = std::make_error_code(std::errc::protocol_error);
                    }
                } else if (!wrote) {
                    // The dedicated client driver can wait for queued writes.
                    // Server workers share their thread with other connections.
                    if (!s.client && implements::reactor::active()) {
                        implements::reactor::suspend();
#if RAINY_USING_WINDOWS
                    } else if (s.wake) {
                        // Socket readiness and queued writes both signal the event.
                        // Keep the bounded fallback for shutdown and deadline checks.
                        WaitForSingleObject(s.wake, static_cast<DWORD>(poll_interval.count()));
#endif
                    } else {
                        foundation::concurrency::unique_lock lock(s.mutex);
                        s.changed.wait_for(lock, poll_interval);
                    }
                }
            }
        } catch (...) {
            error = std::make_error_code(std::errc::io_error);
        }
        state_->terminate(error);
        if (s.stats) {
            foundation::concurrency::unique_lock lock(s.stats->mutex);
            --s.stats->counts.active_connections;
        }
        return error;
    }

    void connection::dispatch(const implements::request_dispatch &handler) {
        auto &s = *state_;
        implements::reactor loop;
        auto serve = [&](state::stream_ptr selected, request input, bool has_body) {
            core::memory::shared_ptr<implements::body_stream> inbound;
            if (has_body && selected->streamed_input && input.method() != "HEAD" && input.method() != "CONNECT") {
                inbound = implements::body_access::attach(input, [&](core::text::string &bytes, std::size_t maximum) {
                    return s.next_body(*selected, bytes, maximum);
                });
            }
            response reply;
            try {
                reply = input.method() == "CONNECT" ? response{http_code::method_not_allowed} : handler(input);
                if (static_cast<unsigned>(reply.status()) < 200) {
                    reply = response{http_code::internal_server_error};
                }
            } catch (...) {
                reply = response{http_code::internal_server_error};
            }
            const auto read_error = implements::body_access::error(inbound);
            if (read_error == std::errc::message_size) {
                reply = response{http_code::payload_too_large};
            } else if (read_error) {
                implements::body_access::expire(inbound);
                foundation::concurrency::unique_lock lock(s.mutex);
                selected->handling = false;
                s.reset(*selected, error_code::internal_error, read_error);
                return;
            }
            implements::body_access::expire(inbound);
            header_fields fields;
            bool prepared = false;
            const bool body_allowed = input.method() != "HEAD" && reply.status() != http_code::no_content &&
                                      reply.status() != http_code::not_modified && reply.status() != http_code::reset_content;
            try {
                const bool preserve_length = reply.streaming() &&
                    (reply.status() == http_code::not_modified ||
                     (input.method() == "HEAD" && reply.status() != http_code::no_content && reply.status() != http_code::reset_content));
                bool encoded = encode_response_fields(reply, fields, preserve_length);
                if (encoded) {
                    encoded = valid_content_length(fields, reply.body().size(), body_allowed || (input.method() == "HEAD" && !reply.streaming()));
                }
                if (!encoded) {
                    reply = response{http_code::internal_server_error};
                    fields.clear();
                    encode_response_fields(reply, fields);
                }
                if (input.method() == "HEAD" && !reply.body().empty()) {
                    bool length = false;
                    for (const auto &[name, value]: fields) {
                        length = length || name == "content-length";
                    }
                    if (!length) {
                        fields.push_back({"content-length", implements::decimal_string(reply.body().size())}); // NOLINT
                    }
                }
                prepared = true;
            } catch (...) {
            }
            {
                foundation::concurrency::unique_lock lock(s.mutex);
                selected->handling = false;
                selected->discard_input = true;
                if (selected->can_receive()) {
                    s.update_window(selected->id, static_cast<std::uint32_t>(selected->incoming_body.size()));
                }
                selected->incoming_body.clear();
                if (selected->input_error == std::errc::message_size && read_error != selected->input_error) {
                    s.reset(*selected, error_code::cancel, selected->input_error);
                } else if (selected->state != stream_state::closed && !prepared) {
                    s.reset(*selected, error_code::internal_error, std::make_error_code(std::errc::io_error));
                } else if (selected->state != stream_state::closed) {
                    selected->outgoing_headers = utility::move(fields);
                    if (body_allowed) {
                        auto source = implements::body_access::take(reply);
                        selected->outgoing_source.swap(source);
                        selected->outgoing_body = reply.body();
                    }
                    selected->outgoing_ready = true;
                }
                s.notify_driver();
            }
        };
        for (;;) {
            state::stream_ptr selected;
            request input;
            bool has_body = false;
            {
                foundation::concurrency::unique_lock lock(s.mutex);
                const auto available = [&] {
                    if (s.finished.load()) {
                        return true;
                    }
                    for (const auto &item: s.streams) {
                        if (item->request_ready && item->state != stream_state::closed) {
                            selected = item;
                            return true;
                        }
                    }
                    return false;
                };
                if (loop.empty()) {
                    s.changed.wait(lock, available);
                } else if (loop.full() || !available() || s.finished.load()) {
                    lock.unlock();
                    loop.advance(s.finished.load());
                    continue;
                }
                if (s.finished.load()) {
                    return;
                }
                selected->request_ready = false;
                selected->handling = true;
                if (selected->tunnel_protocol.empty()) {
                    has_body = selected->can_receive() || !selected->incoming_body.empty() || selected->input_error;
                    input = utility::move(selected->incoming_request);
                }
            }
            if (!selected->tunnel_protocol.empty()) {
                stream_channel channel(*this, selected);
                try {
                    s.on_connect(channel);
                    if (!selected->tunnel_accepted) {
                        channel.reject(http_code::not_implemented);
                    }
                    channel.close_write();
                } catch (...) {
                    channel.reset(std::make_error_code(std::errc::connection_aborted));
                }
                foundation::concurrency::unique_lock lock(s.mutex);
                selected->handling = false;
                selected->limit = foundation::io::net::implements::after(s.request_timeout);
                continue;
            }
            auto fail = [&, selected] {
                foundation::concurrency::unique_lock lock(s.mutex);
                selected->handling = false;
                if (selected->state != stream_state::closed) {
                    try {
                        s.reset(*selected, error_code::internal_error, std::make_error_code(std::errc::io_error));
                    } catch (...) {
                        s.stop_requested = true;
                        s.notify_driver();
                    }
                }
            };
            try {
                loop.start([&, selected, input = utility::move(input),
                            has_body]() mutable { serve(selected, utility::move(input), has_body); },
                           fail);
            } catch (...) {
                fail();
            }
        }
    }

    void connection::accept_connect(connect_handler handler) {
        state_->on_connect = utility::move(handler);
    }

    std::error_code connection::wait_for_connect(implements::deadline limit) {
        auto &s = *state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        if (!s.changed.wait_until(lock, limit, [&] { return s.peer_settings || s.closing.load(); })) {
            return std::make_error_code(std::errc::timed_out);
        }
        if (!s.peer_settings || s.closing.load()) {
            return s.closed_error_ ? s.closed_error_ : closed_error();
        }
        return s.tls_active && s.peer_connect ? std::error_code{} : std::make_error_code(std::errc::protocol_not_supported);
    }

    rain_fn connection::open_connect(core::text::string_view protocol, header_fields headers, implements::deadline limit,
                                     std::uint16_t &status, std::error_code &error) -> core::memory::nebula_ptr<stream_channel> {
        status = 0;
        if (protocol.empty()) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        auto item = core::memory::make_shared<stream>();
        request check;
        core::text::string actual_protocol;
        if (!decode_request_fields(headers, check, &actual_protocol) || core::text::string_view{actual_protocol} != protocol ||
            check.target().scheme() != "https") {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        if ((error = wait_for_connect(limit))) {
            return {};
        }
        item->method = "CONNECT";
        item->tunnel_protocol = utility::move(actual_protocol);
        item->outgoing_headers = utility::move(headers);
        item->outgoing_ready = true;
        item->limit = limit;
        auto &s = *state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        if (!s.client || s.closing.load()) {
            error = closed_error();
            return {};
        }
        s.streams.push_back(item);
        s.notify_driver();
        if (!s.changed.wait_until(lock, limit, [&] { return item->received_headers || item->completed; })) {
            item->cancelled = true;
            s.notify_driver();
            error = std::make_error_code(std::errc::timed_out);
            return {};
        }
        if (item->received_headers) {
            status = static_cast<std::uint16_t>(item->incoming_response.status());
        }
        if (item->error || !item->tunnel_accepted) {
            error = item->error ? item->error : std::make_error_code(std::errc::protocol_error);
            if (!item->error) {
                s.reset(*item, error_code::cancel, error);
            }
            return {};
        }
        return core::memory::make_nebula<stream_channel>(*this, utility::move(item));
    }

    std::size_t stream_channel::read_some(foundation::io::mutable_buffer buffer, std::error_code &error) {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        auto &item = *value_;
        error.clear();
        if (item.error) {
            error = closed_error();
            return 0;
        }
        if (buffer.size() == 0) {
            return 0;
        }
        const auto available = item.tunnel_input.size() - item.tunnel_offset;
        if (available == 0) {
            if (item.can_receive()) {
                error = std::make_error_code(std::errc::operation_would_block);
            }
            return 0;
        }
        const auto count = (core::algorithm::min)(available, buffer.size());
        auto *bytes = static_cast<char *>(buffer.data());
        for (std::size_t i = 0; i < count; ++i) {
            bytes[i] = item.tunnel_input[item.tunnel_offset + i];
        }
        item.tunnel_offset += count;
        if (item.tunnel_offset == item.tunnel_input.size()) {
            item.tunnel_input.clear();
            item.tunnel_offset = 0;
        }
        if (item.can_receive()) {
            s.update_window(item.id, static_cast<std::uint32_t>(count));
        }
        s.notify_driver();
        return count;
    }

    std::size_t stream_channel::write_some(foundation::io::const_buffer buffer, std::error_code &error) {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        auto &item = *value_;
        error.clear();
        if (item.error || !item.can_send() || s.finished.load()) {
            error = closed_error();
            return 0;
        }
        if (buffer.size() == 0) {
            return 0;
        }
        if (!item.tunnel_accepted || s.send_window <= 0 || item.send_window <= 0) {
            error = std::make_error_code(std::errc::operation_would_block);
            return 0;
        }
        const auto window = (core::algorithm::min)(s.send_window, item.send_window);
        const auto maximum = (core::algorithm::min)(static_cast<std::size_t>(window), static_cast<std::size_t>(s.peer_frame_size));
        const auto count = (core::algorithm::min)(buffer.size(), maximum);
        s.queue(frame_type::data, 0, item.id, {static_cast<const char *>(buffer.data()), count});
        s.send_window -= static_cast<std::int64_t>(count);
        item.send_window -= static_cast<std::int64_t>(count);
        s.notify_driver();
        return count;
    }

    rain_fn stream_channel::close_write() noexcept -> void {
        try {
            auto &s = *owner_.state_;
            foundation::concurrency::unique_lock lock(s.mutex);
            auto &item = *value_;
            if (item.tunnel_accepted && item.can_send() && !s.finished.load()) {
                s.queue(frame_type::data, end_stream, item.id);
                s.close_local(item);
                s.notify_driver();
            }
        } catch (...) {
            reset(std::make_error_code(std::errc::not_enough_memory));
        }
    }

    rain_fn stream_channel::reset(std::error_code reason) noexcept -> void {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        const auto code = reason == std::errc::protocol_error ? error_code::protocol_error : error_code::cancel;
        try {
            s.reset(*value_, code, closed_error());
        } catch (...) {
            value_->error = closed_error();
            value_->completed = true;
            s.finish_stream(*value_, true);
            s.notify_driver();
        }
    }

    bool stream_channel::readable() const noexcept {
        foundation::concurrency::unique_lock lock(owner_.state_->mutex);
        return value_->error || !value_->can_receive() || value_->tunnel_offset != value_->tunnel_input.size();
    }

    bool stream_channel::closed() const noexcept {
        foundation::concurrency::unique_lock lock(owner_.state_->mutex);
        return value_->state == stream_state::closed;
    }

    bool stream_channel::failed() const noexcept {
        foundation::concurrency::unique_lock lock(owner_.state_->mutex);
        return static_cast<bool>(value_->error);
    }

    bool stream_channel::wait_readable(implements::deadline limit) {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        return s.changed.wait_until(lock, limit, [&] {
            return value_->error || !value_->can_receive() || value_->tunnel_offset != value_->tunnel_input.size();
        });
    }

    bool stream_channel::wait_writable(implements::deadline limit) {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        return s.changed.wait_until(lock, limit, [&] {
            return value_->error || !value_->can_send() ||
                   (value_->tunnel_accepted && s.send_window > 0 && value_->send_window > 0);
        });
    }

    bool stream_channel::accept(header_fields headers) {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        auto &item = *value_;
        if (s.client || item.headers_sent || item.outgoing_ready || !item.can_send()) {
            return false;
        }
        response reply{http_code::ok, http_version::http_2};
        reply.headers(utility::move(headers));
        if (!encode_response_fields(reply, item.outgoing_headers)) {
            return false;
        }
        item.tunnel_accepted = true;
        item.outgoing_ready = true;
        item.limit = (implements::deadline::max)();
        s.split_headers(item);
        s.notify_driver();
        return item.state != stream_state::closed;
    }

    void stream_channel::reject(http_code status) {
        auto &s = *owner_.state_;
        foundation::concurrency::unique_lock lock(s.mutex);
        auto &item = *value_;
        if (!s.client && !item.outgoing_ready && item.can_send()) {
            encode_response_fields(response{status, http_version::http_2}, item.outgoing_headers);
            item.outgoing_ready = true;
            s.notify_driver();
        }
    }

}
