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
#ifndef RAINY_NETWORKING_HTTP_HTTP2_FRAME_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_FRAME_HPP

#include <cstdint>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>

namespace rainy::networking::http::http2 {
    enum class frame_type : std::uint8_t {
        data,
        headers,
        priority,
        rst_stream,
        settings,
        push_promise,
        ping,
        goaway,
        window_update,
        continuation
    };

    enum class error_code : std::uint32_t {
        no_error,
        protocol_error,
        internal_error,
        flow_control_error,
        settings_timeout,
        stream_closed,
        frame_size_error,
        refused_stream,
        cancel,
        compression_error,
        connect_error,
        enhance_your_calm,
        inadequate_security,
        http_1_1_required
    };

    inline constexpr unsigned settings_enable_connect_protocol = 0x8;
    inline constexpr std::uint32_t max_stream_id = 0x7fffffffu;
    inline constexpr std::uint32_t default_frame_size = 16384;
    inline constexpr std::uint32_t max_frame_size = 0xffffffu;
    inline constexpr std::uint32_t default_window_size = 65535;
    inline constexpr char connection_preface[] = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
    inline constexpr unsigned end_stream = 1;
    inline constexpr unsigned ack = 1;
    inline constexpr unsigned end_headers = 4;
    inline constexpr unsigned padded = 8;
    inline constexpr unsigned priority_present = 32;

    struct frame_header {
        std::uint32_t length{};
        frame_type type{};
        std::uint8_t flags{};
        std::uint32_t stream_id{};
    };

    struct frame {
        frame_header header;
        core::text::string payload;
    };

    RAINY_TOOLKIT_API std::uint32_t read_uint32(core::text::string_view bytes) noexcept;
    RAINY_TOOLKIT_API void append_uint32(core::text::string &bytes, std::uint32_t value);
    RAINY_TOOLKIT_API bool decode_frame_header(core::text::string_view wire, frame_header &header) noexcept;
    RAINY_TOOLKIT_API core::text::string encode_frame(frame_type type, unsigned flags, std::uint32_t stream_id,
                                                      core::text::string_view payload);
    RAINY_TOOLKIT_API error_code validate_frame(const frame_header &header) noexcept;
    RAINY_TOOLKIT_API bool field_fragment(const frame &value, core::text::string_view &fragment) noexcept;
}
#endif
