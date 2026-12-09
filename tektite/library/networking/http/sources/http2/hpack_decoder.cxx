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
#include <rainy/core/type_traits/limits.hpp>
#include <rainy/networking/http/implements/http2/hpack_decoder.hpp>
#include <rainy/networking/http/implements/http2/hpack_huffman.hpp>

namespace rainy::networking::http::http2 {
    namespace {
        bool read_string(core::text::string_view &input, core::text::string &output, std::size_t limit) {
            if (input.empty()) {
                return false;
            }
            const bool huffman = (static_cast<unsigned char>(input.front()) & 0x80u) != 0;
            std::size_t length{};
            if (!hpack_decode_integer(input, 7, length) || length > input.size()) {
                return false;
            }
            const auto encoded = input.substr(0, length);
            input = input.substr(length);
            if (huffman) {
                return hpack_huffman_decode(encoded, output, limit);
            }
            if (length > limit) {
                return false;
            }
            output = core::text::string{encoded};
            return true;
        }
    }

    bool hpack_decode_integer(core::text::string_view &input, const unsigned prefix, std::size_t &value) noexcept {
        if (input.empty() || prefix == 0 || prefix > 8) {
            return false;
        }
        const unsigned mask = (1u << prefix) - 1u;
        value = static_cast<unsigned char>(input.front()) & mask;
        input = input.substr(1);
        if (value < mask) {
            return true;
        }
        for (unsigned shift = 0; !input.empty(); shift += 7) {
            const unsigned byte = static_cast<unsigned char>(input.front());
            input = input.substr(1);
            const auto digit = static_cast<std::size_t>(byte & 127u);
            if (shift >= sizeof(std::size_t) * 8u || digit > ((utility::numeric_limits<std::size_t>::max)() - value) >> shift) {
                return false;
            }
            value += digit << shift;
            if ((byte & 128u) == 0) {
                return true;
            }
        }
        return false;
    }

    void hpack_decoder::table_size_limit(const std::size_t value) noexcept {
        allowed_capacity_ = value;
    }

    hpack_result hpack_decoder::decode(core::text::string_view encoded, header_fields &fields, const std::size_t limit) {
        header_fields decoded;
        bool allow_update = true;
        bool oversized = false;
        std::size_t used = 0;
        while (!encoded.empty()) {
            const unsigned first = static_cast<unsigned char>(encoded.front());
            const bool indexed = (first & 0x80u) != 0;
            const bool insert = (first & 0x40u) != 0 && !indexed;
            const bool update = (first & 0xe0u) == 0x20u;
            const auto prefix = indexed ? 7u : (insert ? 6u : (update ? 5u : 4u));
            std::size_t index{};
            if (!hpack_decode_integer(encoded, prefix, index)) {
                return hpack_result::compression_error;
            }
            if (update) {
                if (!allow_update || index > allowed_capacity_) {
                    return hpack_result::compression_error;
                }
                table_.set_capacity(index);
                continue;
            }
            if (table_.capacity() > allowed_capacity_) {
                return hpack_result::compression_error;
            }
            allow_update = false;

            header_field field;
            if (index != 0 || indexed) {
                if (index == 0 || index > table_.size()) {
                    return hpack_result::compression_error;
                }
                const auto [name, value] = table_.at(index);
                field.name = core::text::string{name};
                if (indexed) {
                    field.value = core::text::string{value};
                }
            } else if (!read_string(encoded, field.name, 1024u * 1024u)) {
                return hpack_result::compression_error;
            }
            if (!indexed && !read_string(encoded, field.value, 1024u * 1024u)) {
                return hpack_result::compression_error;
            }

            if (insert) {
                table_.insert(field);
            }
            if (const auto remaining = limit - used;
                remaining < 32 || field.name.size() > remaining - 32 || field.value.size() > remaining - 32 - field.name.size()) {
                oversized = true;
            } else if (!oversized) {
                used += field.name.size() + field.value.size() + 32;
                decoded.push_back(utility::move(field));
            }
        }
        if (table_.capacity() > allowed_capacity_) {
            return hpack_result::compression_error;
        }
        if (oversized) {
            return hpack_result::header_list_too_large;
        }
        fields.swap(decoded);
        return hpack_result::success;
    }
}
