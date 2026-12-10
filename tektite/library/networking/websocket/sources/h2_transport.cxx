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
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/networking/websocket/implements/h2_transport.hpp>

namespace rainy::networking::websocket::implements {
    h2_transport::h2_transport(http::http2::stream_channel &stream) noexcept : stream_(stream) {}

    std::error_code h2_transport::check() const noexcept {
        if (stop_ && stop_->load()) {
            return std::make_error_code(std::errc::operation_canceled);
        }
        if (foundation::io::net::implements::clock::now() >= limit_) {
            return std::make_error_code(std::errc::timed_out);
        }
        return {};
    }

    deadline h2_transport::wake_at() const noexcept {
        return (core::algorithm::min)(limit_, foundation::io::net::implements::after(std::chrono::milliseconds{20}));
    }

    std::size_t h2_transport::read_some(foundation::io::mutable_buffer buffer, std::error_code &error) {
        while (!(error = check())) {
            const auto count = stream_.read_some(buffer, error);
            if (error != std::errc::operation_would_block) {
                return count;
            }
            stream_.wait_readable(wake_at());
        }
        return 0;
    }

    std::size_t h2_transport::write_some(foundation::io::const_buffer buffer, std::error_code &error) {
        while (!(error = check())) {
            const auto count = stream_.write_some(buffer, error);
            if (error != std::errc::operation_would_block) {
                return count;
            }
            stream_.wait_writable(wake_at());
        }
        return 0;
    }

    void h2_transport::set_deadline(deadline limit) noexcept { limit_ = limit; }
    void h2_transport::set_cancel_flag(const core::concurrency::atomic<bool> &stop) noexcept { stop_ = &stop; }
    void h2_transport::close_write() noexcept { stream_.close_write(); }

    bool h2_transport::failed() const noexcept {
        return stream_.failed();
    }

    void h2_transport::reset(std::error_code error) noexcept {
        stream_.reset(error);
    }

    std::error_code h2_transport::end_of_input() const noexcept {
        return std::make_error_code(std::errc::connection_aborted);
    }

    std::error_code h2_transport::finish_read() {
        char extra;
        std::error_code error;
        return read_some({&extra, 1}, error) != 0 ? std::make_error_code(std::errc::protocol_error) : error;
    }

    void h2_transport::finish(bool graceful) noexcept {
        if (graceful) {
            stream_.close_write();
        } else {
            interrupt();
        }
    }

    void h2_transport::interrupt() noexcept {
        stream_.reset(std::make_error_code(std::errc::connection_aborted));
    }
}
