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
#ifndef RAINY_NETWORKING_HTTP_HTTP2_STREAM_CHANNEL_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_STREAM_CHANNEL_HPP

#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/http2/stream.hpp>

namespace rainy::networking::http::http2 {
    class connection;

    class RAINY_TOOLKIT_API stream_channel {
    public:
        stream_channel(connection &owner, core::memory::shared_ptr<stream> value) noexcept;
        stream_channel(const stream_channel &) = delete;
        stream_channel &operator=(const stream_channel &) = delete;

        std::size_t read_some(foundation::io::mutable_buffer buffer, std::error_code &error);
        std::size_t write_some(foundation::io::const_buffer buffer, std::error_code &error);
        void close_write() noexcept;
        void reset(std::error_code reason) noexcept;
        bool readable() const noexcept;
        bool closed() const noexcept;
        bool failed() const noexcept;
        bool wait_readable(foundation::io::net::implements::deadline limit);
        bool wait_writable(foundation::io::net::implements::deadline limit);
        core::text::string_view protocol() const noexcept;
        const header_fields &headers() const noexcept;
        const request &upgrade_request() const noexcept;
        bool accept(header_fields headers);
        void reject(http_code status);

    private:
        friend class connection;
        connection &owner_;
        core::memory::shared_ptr<stream> value_;
    };
}
#endif
