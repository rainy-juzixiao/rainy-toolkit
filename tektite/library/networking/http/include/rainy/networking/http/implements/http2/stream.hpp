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
#ifndef RAINY_NETWORKING_HTTP_HTTP2_STREAM_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_STREAM_HPP

#include <chrono>
#include <rainy/networking/http/implements/http2/frame.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/response.hpp>
#include <system_error>

namespace rainy::networking::http::http2 {
    enum class stream_state {
        idle,
        open,
        half_closed_local,
        half_closed_remote,
        closed
    };

    struct stream {
        std::uint32_t id{};
        stream_state state{stream_state::idle};
        std::int64_t send_window{default_window_size};
        std::int64_t receive_window{default_window_size};
        std::chrono::steady_clock::time_point limit{};
        header_fields outgoing_headers;
        core::text::string outgoing_body;
        core::text::string incoming_body;
        std::size_t written{};
        request incoming_request;
        response incoming_response;
        core::text::string method;
        std::error_code error;
        bool outgoing_ready{false};
        bool headers_sent{false};
        bool received_headers{false};
        bool received_trailers{false};
        bool request_ready{false};
        bool handling{false};
        bool completed{false};
        bool cancelled{false};

        bool can_send() const noexcept;
        bool can_receive() const noexcept;
        void close_local() noexcept;
        void close_remote() noexcept;
    };

    bool encode_request_fields(const request &message, header_fields &fields);
    bool decode_request_fields(const header_fields &fields, request &message);
    bool encode_response_fields(const response &message, header_fields &fields);
    bool decode_response_fields(const header_fields &fields, response &message);
    bool valid_trailers(const header_fields &fields) noexcept;
    bool valid_content_length(const header_fields &fields, std::size_t length, bool body_allowed) noexcept;
}
#endif
