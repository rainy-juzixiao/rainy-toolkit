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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_CHANNEL_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_CHANNEL_HPP
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>

namespace rainy::networking::websocket::implements {
    using foundation::io::net::implements::deadline;
    class message_channel {
    public:
        virtual ~message_channel() = default;
        virtual std::size_t read_some(foundation::io::mutable_buffer, std::error_code &) = 0;
        virtual std::size_t write_some(foundation::io::const_buffer, std::error_code &) = 0;
        virtual void set_deadline(deadline limit) noexcept = 0;
        virtual void set_cancel_flag(const core::concurrency::atomic<bool> &stop) noexcept = 0;
        virtual void close_write() noexcept = 0;
        virtual bool failed() const noexcept { return false; }
        virtual void reset(std::error_code) noexcept { finish(false); }
        virtual std::error_code end_of_input() const noexcept {
            return std::make_error_code(std::errc::connection_reset);
        }
        virtual std::error_code finish_read() { return {}; }
        virtual void finish(bool graceful) noexcept = 0;
        virtual void interrupt() noexcept = 0;
    };
}
#endif
