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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_H1_TRANSPORT_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_H1_TRANSPORT_HPP
#include <rainy/networking/websocket/implements/channel.hpp>

namespace rainy::networking::websocket::implements {
    class RAINY_TOOLKIT_API h1_transport final : public message_channel {
    public:
        explicit h1_transport(foundation::io::net::implements::deadline_stream &wire) noexcept;
        std::size_t read_some(foundation::io::mutable_buffer buffer, std::error_code &error) override;
        std::size_t write_some(foundation::io::const_buffer buffer, std::error_code &error) override;
        void set_deadline(deadline limit) noexcept override;
        void set_cancel_flag(const core::concurrency::atomic<bool> &stop) noexcept override;
        void close_write() noexcept override;
        void finish(bool graceful) noexcept override;
        void interrupt() noexcept override;
    private:
        foundation::io::net::implements::deadline_stream &wire_;
    };
}
#endif
