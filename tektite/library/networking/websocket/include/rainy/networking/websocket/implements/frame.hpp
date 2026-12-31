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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_FRAME_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_FRAME_HPP
#include <cstdint>
#include <rainy/networking/websocket/frame.hpp>
#include <rainy/networking/websocket/implements/channel.hpp>
#include <system_error>

namespace rainy::networking::websocket::implements {
    enum class opcode : unsigned char {
        continuation = 0,
        text = 1,
        binary = 2,
        close = 8,
        ping = 9,
        pong = 10
    };

    struct frame {
        opcode code{};
        bool final{};
        bool compressed{};
        core::text::string payload;
    };

    bool control(opcode code) noexcept;
    bool valid_close_code(std::uint16_t value) noexcept;
    RAINY_TOOLKIT_API std::uint16_t read_close_code(core::text::string_view payload) noexcept;
    core::text::string close_payload(close_code code, core::text::string_view reason);

    rain_fn maximum_wire_size(std::size_t limit) noexcept -> std::size_t;

    // Reports a complete unmasked frame or a header that read_frame can reject immediately.
    rain_fn client_frame_ready(core::text::string_view pending, bool fragmented, std::size_t remaining, bool allow_rsv1 = false)
        -> bool;
    RAINY_TOOLKIT_API rain_fn read_frame(message_channel &wire, core::text::string &pending, frame &value, bool expect_mask,
                                         bool fragmented, std::size_t remaining, bool allow_rsv1 = false) -> std::error_code;
    RAINY_TOOLKIT_API rain_fn write_frame(message_channel &wire, opcode code, core::text::string_view payload, bool mask,
                                          bool compressed = false) -> std::error_code;
}
#endif
