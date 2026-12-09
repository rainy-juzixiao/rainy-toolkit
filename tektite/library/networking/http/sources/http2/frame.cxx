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
#include <rainy/networking/http/implements/http2/frame.hpp>

namespace rainy::networking::http::http2 {
    std::uint32_t read_uint32(const core::text::string_view bytes) noexcept {
        std::uint32_t value = 0;
        if (bytes.size() >= 4) {
            for (unsigned i = 0; i != 4; ++i) {
                value = (value << 8) | static_cast<unsigned char>(bytes[i]);
            }
        }
        return value;
    }

    void append_uint32(core::text::string &bytes, const std::uint32_t value) {
        for (unsigned remaining = 32; remaining != 0; remaining -= 8) {
            bytes += static_cast<char>((value >> (remaining - 8)) & 0xffu);
        }
    }

    bool decode_frame_header(const core::text::string_view wire, frame_header &header) noexcept {
        if (wire.size() < 9) {
            return false;
        }
        header.length = (static_cast<std::uint32_t>(static_cast<unsigned char>(wire[0])) << 16) |
                        (static_cast<unsigned>(static_cast<unsigned char>(wire[1])) << 8) | static_cast<unsigned char>(wire[2]);
        header.type = static_cast<frame_type>(static_cast<unsigned char>(wire[3]));
        header.flags = static_cast<unsigned char>(wire[4]);
        header.stream_id = read_uint32(wire.substr(5)) & max_stream_id;
        return true;
    }

    core::text::string encode_frame(frame_type type, const unsigned flags, const std::uint32_t stream_id,
                                    const core::text::string_view payload) {
        if (payload.size() > max_frame_size || stream_id > max_stream_id || flags > 255) {
            return {};
        }
        const auto size = payload.size();
        core::text::string wire;
        wire.reserve(9 + size);
        wire += static_cast<char>((size >> 16) & 0xffu);
        wire += static_cast<char>((size >> 8) & 0xffu);
        wire += static_cast<char>(size & 0xffu);
        wire += static_cast<char>(type);
        wire += static_cast<char>(flags);
        append_uint32(wire, stream_id);
        if (size != 0) {
            wire.append(payload.data(), size);
        }
        return wire;
    }

    error_code validate_frame(const frame_header &header) noexcept {
        switch (header.type) {
            case frame_type::settings:
                if (header.stream_id != 0) {
                    return error_code::protocol_error;
                }
                return header.length % 6 != 0 || ((header.flags & ack) && header.length != 0) ? error_code::frame_size_error
                                                                                              : error_code::no_error;
            case frame_type::ping:
                if (header.stream_id != 0) {
                    return error_code::protocol_error;
                }
                return header.length != 8 ? error_code::frame_size_error : error_code::no_error;
            case frame_type::goaway:
                if (header.stream_id != 0) {
                    return error_code::protocol_error;
                }
                return header.length < 8 ? error_code::frame_size_error : error_code::no_error;
            case frame_type::window_update:
                return header.length != 4 ? error_code::frame_size_error : error_code::no_error;
            case frame_type::rst_stream:
                if (header.stream_id == 0) {
                    return error_code::protocol_error;
                }
                return header.length != 4 ? error_code::frame_size_error : error_code::no_error;
            case frame_type::priority:
                if (header.stream_id == 0) {
                    return error_code::protocol_error;
                }
                return header.length != 5 ? error_code::frame_size_error : error_code::no_error;
            case frame_type::data:
            case frame_type::headers:
            case frame_type::continuation:
            case frame_type::push_promise:
                return header.stream_id == 0 ? error_code::protocol_error : error_code::no_error;
            default:
                return error_code::no_error;
        }
    }

    bool field_fragment(const frame &value, core::text::string_view &fragment) noexcept {
        fragment = value.payload;
        const auto kind = value.header.type;
        std::size_t offset = 0;
        std::size_t padding = 0;
        if ((kind == frame_type::data || kind == frame_type::headers) && (value.header.flags & padded)) {
            if (fragment.empty()) {
                return false;
            }
            offset = 1;
            padding = static_cast<unsigned char>(fragment[0]);
        }
        if (kind == frame_type::headers && (value.header.flags & priority_present)) {
            if (fragment.size() - offset < 5 || (read_uint32(fragment.substr(offset)) & max_stream_id) == value.header.stream_id) {
                return false;
            }
            offset += 5;
        }
        if (padding > fragment.size() - offset) {
            return false;
        }
        fragment = fragment.substr(offset, fragment.size() - offset - padding);
        return true;
    }
}
