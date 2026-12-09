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
#include <rainy/networking/http/implements/http2/hpack_decoder.hpp>
#include <rainy/networking/http/implements/http2/hpack_encoder.hpp>
#include <rainy/networking/http/implements/http2/hpack_huffman.hpp>

namespace {
    rainy::core::text::string from_hex(rainy::core::text::string_view input) {
        const auto nibble = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
        rainy::core::text::string output;
        for (std::size_t i = 0; i < input.size(); i += 2) {
            output += static_cast<char>((nibble(input[i]) << 4) | nibble(input[i + 1]));
        }
        return output;
    }
}

TEST_CASE("HPACK RFC 7541 Appendix C integer and field forms") {
    using rainy::networking::http::header_fields;
    using rainy::networking::http::http2::hpack_decode_integer;
    using rainy::networking::http::http2::hpack_decoder;
    using rainy::networking::http::http2::hpack_encode_integer;
    using rainy::networking::http::http2::hpack_result;
    struct integer_example {
        unsigned prefix;
        std::size_t value;
        const char *hex;
    };
    const integer_example cases[] = {{5, 10, "0a"}, {5, 1337, "1f9a0a"}, {8, 42, "2a"}};
    for (const auto &example: cases) {
        rainy::core::text::string bytes;
        hpack_encode_integer(bytes, example.value, example.prefix);
        CHECK(bytes == from_hex(example.hex));
        rainy::core::text::string_view input = bytes;
        std::size_t decoded{};
        REQUIRE(hpack_decode_integer(input, example.prefix, decoded));
        CHECK(decoded == example.value);
        CHECK(input.empty());
    }
    struct field_example {
        const char *hex;
        const char *name;
        const char *value;
    };
    const field_example fields[] = {{"400a637573746f6d2d6b65790d637573746f6d2d686561646572", "custom-key", "custom-header"},
                                    {"040c2f73616d706c652f70617468", ":path", "/sample/path"},
                                    {"100870617373776f726406736563726574", "password", "secret"},
                                    {"82", ":method", "GET"}};
    hpack_decoder decoder;
    for (const auto &example: fields) {
        header_fields decoded;
        REQUIRE(decoder.decode(from_hex(example.hex), decoded, 1024) == hpack_result::success);
        REQUIRE(decoded.size() == 1);
        CHECK(decoded.front().name == example.name);
        CHECK(decoded.front().value == example.value);
    }
}

TEST_CASE("HPACK RFC 7541 Appendix C request and response sequences") {
    using namespace rainy::networking::http::http2;
    using rainy::networking::http::header_fields;
    const char *requests[][3] = {
        {"828684410f7777772e6578616d706c652e636f6d", "828684be58086e6f2d6361636865",
         "828785bf400a637573746f6d2d6b65790c637573746f6d2d76616c7565"},
        {"828684418cf1e3c2e5f23a6ba0ab90f4ff", "828684be5886a8eb10649cbf", "828785bf408825a849e95ba97d7f8925a849e95bb8e8b4bf"}};
    for (const auto &sequence: requests) {
        hpack_decoder decoder;
        header_fields fields;
        for (const auto *block: sequence) {
            REQUIRE(decoder.decode(from_hex(block), fields, 4096) == hpack_result::success);
            REQUIRE(fields.size() >= 4);
            CHECK(fields[0].value == "GET");
            CHECK(fields[3].value == "www.example.com");
        }
        CHECK(fields.back().value == "custom-value");
    }
    const char *responses[][3] = {
        {"4803333032580770726976617465611d4d6f6e2c203231204f637420323031332032303a31333a323120474d546e1768747470733a2f2f7777772e657861"
         "6d706c652e636f6d",
         "4803333037c1c0bf",
         "88c1611d4d6f6e2c203231204f637420323031332032303a31333a323220474d54c05a04677a69707738666f6f3d4153444a4b48514b425a584f5157454f"
         "50495541585157454f49553b206d61782d6167653d333630303b2076657273696f6e3d31"},
        {"488264025885aec3771a4b6196d07abe941054d444a8200595040b8166e082a62d1bff6e919d29ad171863c78f0b97c8e9ae82ae43d3",
         "4883640effc1c0bf",
         "88c16196d07abe941054d444a8200595040b8166e084a62d1bffc05a839bd9ab77ad94e7821dd7f2e6c7b335dfdfcd5b3960d5af27087f3672c1ab270fb5"
         "291f9587316065c003ed4ee5b1063d5007"}};
    for (const auto &sequence: responses) {
        hpack_decoder decoder;
        header_fields fields;
        REQUIRE(decoder.decode(from_hex(sequence[0]), fields, 4096) == hpack_result::success);
        REQUIRE(fields.front().value == "302");
        REQUIRE(decoder.decode(from_hex(sequence[1]), fields, 4096) == hpack_result::success);
        REQUIRE(fields.front().value == "307");
        REQUIRE(decoder.decode(from_hex(sequence[2]), fields, 4096) == hpack_result::success);
        REQUIRE(fields.front().value == "200");
        CHECK(fields.back().name == "set-cookie");
    }
}

TEST_CASE("HPACK encodes response fields using the matching header name and value") {
    using rainy::networking::http::header_fields;
    using rainy::networking::http::http2::hpack_decoder;
    using rainy::networking::http::http2::hpack_encoder;
    using rainy::networking::http::http2::hpack_result;

    hpack_encoder encoder;
    CHECK(encoder.encode({{":status", "200"}}) == from_hex("88"));

    hpack_decoder decoder;
    header_fields decoded;
    const auto block = encoder.encode({{":status", "201"}, {"Content-Type", "text/plain"}});
    REQUIRE(decoder.decode(block, decoded, 1024) == hpack_result::success);
    REQUIRE(decoded.size() == 2);
    CHECK(decoded[0].name == ":status");
    CHECK(decoded[0].value == "201");
    CHECK(decoded[1].name == "content-type");
    CHECK(decoded[1].value == "text/plain");
}

TEST_CASE("HPACK validates Huffman termination, table eviction and index bounds") {
    using namespace rainy::networking::http::http2;
    using rainy::networking::http::header_fields;
    rainy::core::text::string octets;
    for (unsigned i = 0; i < 256; ++i) {
        octets += static_cast<char>(i);
    }
    rainy::core::text::string decoded;
    REQUIRE(hpack_huffman_decode(hpack_huffman_encode(octets), decoded, 256));
    CHECK(decoded == octets);
    CHECK_FALSE(hpack_huffman_decode(from_hex("ff"), decoded, 256));
    CHECK_FALSE(hpack_huffman_decode(from_hex("fffffffc"), decoded, 256));
    CHECK_FALSE(hpack_huffman_decode(hpack_huffman_encode(octets), decoded, 255));

    hpack_encoder encoder;
    hpack_decoder decoder;
    const header_fields original{{"x-first", "example"}};
    header_fields fields;
    REQUIRE(decoder.decode(encoder.encode(original), fields, 1024) == hpack_result::success);
    CHECK(encoder.encode(original) == from_hex("be"));
    encoder.peer_table_size(0);
    decoder.table_size_limit(0);
    REQUIRE(decoder.decode(encoder.encode({}), fields, 1024) == hpack_result::success);
    CHECK(decoder.decode(from_hex("be"), fields, 1024) == hpack_result::compression_error);
    CHECK(decoder.decode(from_hex("8220"), fields, 1024) == hpack_result::compression_error);
    CHECK(decoder.decode(from_hex("21"), fields, 1024) == hpack_result::compression_error);
    CHECK(decoder.decode(from_hex("80"), fields, 1024) == hpack_result::compression_error);
}
