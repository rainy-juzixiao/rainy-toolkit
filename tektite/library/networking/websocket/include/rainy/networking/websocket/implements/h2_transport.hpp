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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_H2_TRANSPORT_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_H2_TRANSPORT_HPP
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/websocket/implements/channel.hpp>

namespace rainy::networking::websocket::implements {
    class RAINY_TOOLKIT_API h2_transport final : public message_channel {
    public:
        explicit h2_transport(http::http2::stream_channel &stream) noexcept;
        std::size_t read_some(foundation::io::mutable_buffer buffer, std::error_code &error) override;
        std::size_t write_some(foundation::io::const_buffer buffer, std::error_code &error) override;
        void set_deadline(deadline limit) noexcept override;
        void set_cancel_flag(const core::concurrency::atomic<bool> &stop) noexcept override;
        void close_write() noexcept override;
        bool failed() const noexcept override;
        void reset(std::error_code error) noexcept override;
        std::error_code end_of_input() const noexcept override;
        std::error_code finish_read() override;
        void finish(bool graceful) noexcept override;
        void interrupt() noexcept override;
    private:
        std::error_code check() const noexcept;
        deadline wake_at() const noexcept;
        http::http2::stream_channel &stream_;
        deadline limit_{(deadline::max)()};
        const core::concurrency::atomic<bool> *stop_{};
    };
}
#endif
