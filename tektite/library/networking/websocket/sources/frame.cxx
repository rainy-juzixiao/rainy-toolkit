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
#include <rainy/networking/websocket/implements/frame.hpp>
#include <rainy/core/system.hpp>

namespace rainy::networking::websocket::implements {
    namespace {
        std::error_code read_exact(foundation::io::net::implements::deadline_stream &wire, core::text::string &pending,
                                   char *bytes, std::size_t count) noexcept {
            const auto buffered = pending.size() < count ? pending.size() : count;
            for (std::size_t i = 0; i < buffered; ++i) {
                bytes[i] = pending[i];
            }
            if (buffered != 0) {
                pending.erase(0, buffered);
            }
            std::size_t offset = buffered;
            while (offset < count) {
                std::error_code error;
                const auto read = wire.read_some({bytes + offset, count - offset}, error);
                if (error) {
                    return error;
                }
                if (read == 0) {
                    return std::make_error_code(std::errc::connection_reset);
                }
                offset += read;
            }
            return {};
        }

        bool known_opcode(opcode code) noexcept {
            switch (code) {
                case opcode::continuation:
                case opcode::text:
                case opcode::binary:
                case opcode::close:
                case opcode::ping:
                case opcode::pong:
                    return true;
            }
            return false;
        }
    }

    bool control(opcode code) noexcept {
        return static_cast<unsigned>(code) >= 8;
    }

    bool valid_close_code(std::uint16_t value) noexcept {
        return (value >= 1000 && value <= 1003) || (value >= 1007 && value <= 1014) || (value >= 3000 && value <= 4999);
    }

    std::uint16_t read_close_code(core::text::string_view payload) noexcept {
        return static_cast<std::uint16_t>((static_cast<unsigned char>(payload[0]) << 8) | static_cast<unsigned char>(payload[1]));
    }

    core::text::string close_payload(close_code code, core::text::string_view reason) {
        core::text::string bytes;
        const auto status = static_cast<std::uint16_t>(code);
        bytes += static_cast<char>(status >> 8);
        bytes += static_cast<char>(status);
        if (!reason.empty()) {
            bytes.append(reason.data(), reason.size());
        }
        return bytes;
    }

    std::error_code read_frame(foundation::io::net::implements::deadline_stream &wire, core::text::string &pending,
                               frame &value, bool expect_mask, bool fragmented, std::size_t remaining) {
        char header[2];
        if (const auto error = read_exact(wire, pending, header, sizeof(header))) {
            return error;
        }
        const auto first = static_cast<unsigned char>(header[0]);
        const auto second = static_cast<unsigned char>(header[1]);
        const auto code = static_cast<opcode>(first & 0xf);
        const bool final = (first & 0x80) != 0;
        const bool masked = (second & 0x80) != 0;
        const auto marker = second & 0x7f;
        if ((first & 0x70) != 0 || masked != expect_mask || !known_opcode(code) ||
            (control(code) ? (!final || marker > 125) : ((code == opcode::continuation) != fragmented))) {
            return std::make_error_code(std::errc::protocol_error);
        }

        std::uint64_t length = marker;
        if (marker >= 126) {
            unsigned char extra[8];
            const auto width = marker == 126 ? 2u : 8u;
            if (const auto error = read_exact(wire, pending, reinterpret_cast<char *>(extra), width)) {
                return error;
            }
            if (width == 8 && (extra[0] & 0x80) != 0) {
                return std::make_error_code(std::errc::protocol_error);
            }
            length = 0;
            for (unsigned i = 0; i < width; ++i) {
                length = (length << 8) | extra[i];
            }
            if (length < (width == 2 ? 126u : 65536u)) {
                return std::make_error_code(std::errc::protocol_error);
            }
        }
        if (!control(code) && (length > remaining || length > core::text::string::max_size())) {
            return std::make_error_code(std::errc::message_size);
        }

        char key[4];
        if (masked) {
            if (const auto error = read_exact(wire, pending, key, sizeof(key))) {
                return error;
            }
        }
        value.code = code;
        value.final = final;
        value.payload.resize(static_cast<std::size_t>(length));
        if (const auto error = read_exact(wire, pending, value.payload.data(), value.payload.size())) {
            return error;
        }
        if (masked) {
            for (std::size_t i = 0; i < value.payload.size(); ++i) {
                value.payload[i] ^= key[i % sizeof(key)];
            }
        }
        return {};
    }

    std::error_code write_frame(foundation::io::net::implements::deadline_stream &wire, opcode code,
                                core::text::string_view payload, bool mask) {
        core::text::string output;
        output += static_cast<char>(0x80 | static_cast<unsigned>(code));
        const auto bytes = static_cast<std::uint64_t>(payload.size());
        const auto flag = mask ? 0x80u : 0u;
        if (bytes <= 125) {
            output += static_cast<char>(flag | bytes);
        } else {
            const auto width = bytes <= 65535 ? 2u : 8u;
            output += static_cast<char>(flag | (width == 2 ? 126u : 127u));
            for (unsigned i = width; i > 0; --i) {
                output += static_cast<char>(bytes >> ((i - 1) * 8));
            }
        }
        if (mask) {
            char key[4];
            if (!core::system::system_random(key, sizeof(key))) {
                return std::make_error_code(std::errc::io_error);
            }
            output.append(key, sizeof(key));
            for (std::size_t i = 0; i < payload.size(); ++i) {
                output += static_cast<char>(payload[i] ^ key[i % sizeof(key)]);
            }
        } else if (!payload.empty()) {
            output.append(payload.data(), payload.size());
        }
        std::error_code error;
        const auto written = foundation::io::write(wire, foundation::io::const_buffer{output.data(), output.size()}, error);
        return !error && written != output.size() ? std::make_error_code(std::errc::io_error) : error;
    }
}
