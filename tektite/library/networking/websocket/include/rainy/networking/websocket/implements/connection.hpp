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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_CONNECTION_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_CONNECTION_HPP
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/container/optional.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/networking/websocket/implements/frame.hpp>
#include <rainy/networking/websocket/implements/h1_transport.hpp>
#include <rainy/networking/websocket/implements/handshake.hpp>
#include <rainy/networking/websocket/implements/permessage_deflate.hpp>
#include <rainy/networking/websocket/result.hpp>

namespace rainy::networking::websocket::implements {
    using foundation::io::net::implements::deadline;

    result operation_result(std::error_code error = {});

    class session {
    public:
        session(bool client, std::chrono::milliseconds timeout, std::size_t limit) noexcept;

        void attach_stop(const core::concurrency::atomic<bool> &stop, const deadline &limit) noexcept;
        void mark_upgraded();
        void mark_upgraded(message_channel &channel) noexcept;
        rain_fn set_permessage_deflate(bool enabled) noexcept -> void;
        transport_policy negotiated_transport() const noexcept;

        RAINY_NODISCARD rain_fn negotiated_permessage_deflate() const noexcept -> bool {
            return is_open() && compression_;
        }

        bool is_open() const noexcept;
        result send(message_type type, core::text::string_view payload);
        result receive(message &out);
        rain_fn poll(message &out, bool &received, core::text::string &pong, std::chrono::milliseconds budget) -> std::error_code;
        result ping(core::text::string_view payload);
        result close(close_code code, core::text::string_view reason);

        void request_shutdown(deadline limit);
        void interrupt() noexcept;
        void discard() noexcept;

        http::http1::connection wire;
        core::text::string selected;

    private:
        std::error_code closed_error() const noexcept;
        rain_fn transmit(opcode code, core::text::string_view payload, deadline limit, bool compressed = false) -> std::error_code;
        rain_fn remaining_wire_size() const noexcept -> std::size_t;
        rain_fn append_data(frame &value) -> std::error_code;
        rain_fn receive_locked(message *out, deadline limit, bool awaiting_close) -> std::error_code;
        std::error_code handle_control(const frame &value, deadline limit, bool awaiting_close);
        std::error_code fail(std::error_code error, deadline limit, bool awaiting_close);
        void shutdown_locked(deadline limit);
        void finish(bool graceful) noexcept;

        const bool client_;
        const std::chrono::milliseconds timeout_;
        const std::size_t limit_;
        h1_transport h1_{wire};
        message_channel *channel_{&h1_};
        core::text::string pending_;
        deadline frame_limit_{(deadline::max)()};
        message partial_;
        bool fragmented_{};
        bool partial_compressed_{};
        bool compression_{};
#if RAINY_HAS_COMPRESSION
        core::container::optional<permessage_deflate_encoder> encoder_;
        core::container::optional<permessage_deflate_decoder> decoder_;
#endif
        foundation::concurrency::mutex operation_mutex_;
        foundation::concurrency::mutex socket_mutex_;
        core::concurrency::atomic<bool> open_{false};
        const core::concurrency::atomic<bool> no_cancel_{false};
        const core::concurrency::atomic<bool> *stop_{&no_cancel_};
        const deadline *shutdown_limit_{nullptr};
    };
}
#endif
