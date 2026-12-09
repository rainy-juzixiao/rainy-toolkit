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
#include <rainy/networking/http/implements/http2/frame.hpp>

TEST_CASE("HTTP/2 frame header and payload round trips") {
    using namespace rainy::networking::http::http2;
    using rainy::core::text::string_view;
    const frame_type types[] = {frame_type::data,         frame_type::headers,          frame_type::priority,
                                frame_type::rst_stream,   frame_type::settings,         frame_type::push_promise,
                                frame_type::ping,         frame_type::goaway,           frame_type::window_update,
                                frame_type::continuation, static_cast<frame_type>(0xff)};
    for (auto type: types) {
        const auto wire = encode_frame(type, 0, 1, "body");
        frame_header header;
        REQUIRE(decode_frame_header(wire, header));
        CHECK(header.length == 4);
        CHECK(header.stream_id == 1);
        CHECK(header.type == type);
        CHECK(string_view{wire}.substr(9) == "body");
    }
    frame_header fields;
    CHECK_FALSE(decode_frame_header("short", fields));
    CHECK(encode_frame(frame_type::data, 0, 0x80000000u, {}).empty());
    CHECK(validate_frame({4, frame_type::data, 0, 0}) == error_code::protocol_error);
    CHECK(validate_frame({8, frame_type::ping, 0, 1}) == error_code::protocol_error);
    CHECK(validate_frame({6, frame_type::settings, ack, 0}) == error_code::frame_size_error);
    CHECK(validate_frame({7, frame_type::goaway, 0, 0}) == error_code::frame_size_error);
    CHECK(validate_frame({3, frame_type::window_update, 0, 1}) == error_code::frame_size_error);
    CHECK(validate_frame({4, frame_type::rst_stream, 0, 0}) == error_code::protocol_error);
    CHECK(validate_frame({4, static_cast<frame_type>(0xff), 0xff, 0}) == error_code::no_error);
}

TEST_CASE("HTTP/2 frame padding and header priority are separated from data") {
    using namespace rainy::networking::http::http2;
    rainy::core::text::string_view fragment;
    const frame data{{5, frame_type::data, padded, 1},
                     rainy::core::text::string{"\x01"
                                               "abc\x00",
                                               5}};
    REQUIRE(field_fragment(data, fragment));
    CHECK(fragment == "abc");
    const frame invalid{{2, frame_type::headers, padded, 1},
                        rainy::core::text::string{"\x02"
                                                  "x",
                                                  2}};
    CHECK_FALSE(field_fragment(invalid, fragment));
    const frame priority{{6, frame_type::headers, priority_present, 1},
                         rainy::core::text::string{"\x00\x00\x00\x00\x10"
                                                   "x",
                                                   6}};
    REQUIRE(field_fragment(priority, fragment));
    CHECK(fragment == "x");
}
