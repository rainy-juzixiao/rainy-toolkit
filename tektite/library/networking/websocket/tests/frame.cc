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
#include <catch2/catch_test_macros.hpp>
#include <rainy/networking/websocket/implements/frame.hpp>
#include <rainy/networking/websocket/implements/h1_transport.hpp>
#include <rainy/networking/websocket/implements/utf8.hpp>

namespace {
    using namespace rainy::networking::websocket::implements;
    using rainy::core::text::string;

    template <std::size_t Size>
    string bytes(const char (&buffer)[Size]) {
        return {buffer, Size - 1};
    }
}

TEST_CASE("WebSocket decodes frame lengths and the RFC masking vector", "[websocket-frame]") {
    rainy::foundation::io::net::implements::deadline_stream stream;
    h1_transport wire(stream);
    auto input = bytes("\x81\x85\x37\xfa\x21\x3d\x7f\x9f\x4d\x51\x58");
    frame value;
    REQUIRE_FALSE(read_frame(wire, input, value, true, false, 5));
    CHECK(value.code == opcode::text);
    CHECK(value.final);
    CHECK(value.payload == "Hello");
    CHECK(input.empty());

    for (const unsigned size: {125u, 126u, 65536u}) {
        CAPTURE(size);
        if (size == 125) {
            input = bytes("\x82\x7d");
        } else if (size == 126) {
            input = bytes("\x82\x7e\x00\x7e");
        } else {
            input = bytes("\x82\x7f\x00\x00\x00\x00\x00\x01\x00\x00");
        }
        input += string(size, 'x');
        REQUIRE_FALSE(read_frame(wire, input, value, false, false, size));
        CHECK(value.code == opcode::binary);
        CHECK(value.payload.size() == size);
        CHECK(input.empty());
    }
}

TEST_CASE("WebSocket rejects invalid frame metadata before reading a payload", "[websocket-frame]") {
    rainy::foundation::io::net::implements::deadline_stream stream;
    h1_transport wire(stream);
    frame value;
    auto unmasked = bytes("\x81\x00");
    CHECK(read_frame(wire, unmasked, value, true, false, 1000) == std::errc::protocol_error);
    auto masked = bytes("\x81\x80");
    CHECK(read_frame(wire, masked, value, false, false, 1000) == std::errc::protocol_error);
    string malformed[]{
        bytes("\xc1\x00"), bytes("\x83\x00"), bytes("\x09\x00"), bytes("\x89\x7e"),
        bytes("\x80\x00"), bytes("\x81\x7e\x00\x05"),
        bytes("\x81\x7f\x80\x00\x00\x00\x00\x00\x00\x00")
    };
    for (auto &input: malformed) {
        CHECK(read_frame(wire, input, value, false, false, 1000) == std::errc::protocol_error);
    }
    auto too_large = bytes("\x82\x08");
    CHECK(read_frame(wire, too_large, value, false, false, 7) == std::errc::message_size);
}

TEST_CASE("WebSocket UTF-8 validation handles scalar boundaries", "[websocket-frame]") {
    CHECK(valid_utf8(bytes("\x00\xe2\x82\xac\xf4\x8f\xbf\xbf")));
    CHECK_FALSE(valid_utf8(bytes("\x80")));
    CHECK_FALSE(valid_utf8(bytes("\xc0\x80")));
    CHECK_FALSE(valid_utf8(bytes("\xed\xa0\x80")));
    CHECK_FALSE(valid_utf8(bytes("\xf4\x90\x80\x80")));
    CHECK_FALSE(valid_utf8(bytes("\xe2\x82")));
}
