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
#include <rainy/networking/websocket/implements/sha1.hpp>
#include <cstdint>

namespace rainy::networking::websocket::implements {
    namespace {
        constexpr std::uint32_t rotate(std::uint32_t value, unsigned count) noexcept {
            return (value << count) | (value >> (32 - count));
        }

        void compress(std::uint32_t (&state)[5], const unsigned char *block) noexcept {
            std::uint32_t words[80];
            for (unsigned i = 0; i < 16; ++i) {
                const auto *p = block + i * 4;
                words[i] = (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
            }
            for (unsigned i = 16; i < 80; ++i) {
                words[i] = rotate(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
            }

            auto a = state[0];
            auto b = state[1];
            auto c = state[2];
            auto d = state[3];
            auto e = state[4];
            for (unsigned i = 0; i < 80; ++i) {
                std::uint32_t mix;
                std::uint32_t constant;
                if (i < 20) {
                    mix = (b & c) | (~b & d);
                    constant = 0x5a827999;
                } else if (i < 40) {
                    mix = b ^ c ^ d;
                    constant = 0x6ed9eba1;
                } else if (i < 60) {
                    mix = (b & c) | (b & d) | (c & d);
                    constant = 0x8f1bbcdc;
                } else {
                    mix = b ^ c ^ d;
                    constant = 0xca62c1d6;
                }
                const auto next = rotate(a, 5) + mix + e + constant + words[i];
                e = d;
                d = c;
                c = rotate(b, 30);
                b = a;
                a = next;
            }
            state[0] += a;
            state[1] += b;
            state[2] += c;
            state[3] += d;
            state[4] += e;
        }
    }

    core::text::string sha1(core::text::string_view bytes) {
        std::uint32_t state[]{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
        const auto bits = static_cast<std::uint64_t>(bytes.size()) * 8;
        while (bytes.size() >= 64) {
            compress(state, reinterpret_cast<const unsigned char *>(bytes.data()));
            bytes.remove_prefix(64);
        }
        unsigned char tail[128]{};
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            tail[i] = static_cast<unsigned char>(bytes[i]);
        }
        tail[bytes.size()] = 0x80;
        const auto blocks = bytes.size() < 56 ? 64u : 128u;
        for (unsigned i = 0; i < 8; ++i) {
            tail[blocks - 1 - i] = static_cast<unsigned char>(bits >> (i * 8));
        }
        compress(state, tail);
        if (blocks == 128) {
            compress(state, tail + 64);
        }
        core::text::string digest;
        for (const auto word: state) {
            for (int shift = 24; shift >= 0; shift -= 8) {
                digest += static_cast<char>(word >> shift);
            }
        }
        return digest;
    }
}
