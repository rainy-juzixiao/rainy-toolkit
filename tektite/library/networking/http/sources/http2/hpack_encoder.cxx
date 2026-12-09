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
#include <rainy/networking/http/implements/http2/hpack_encoder.hpp>

namespace rainy::networking::http::http2 {
    namespace {
        void append_string(core::text::string &output, const core::text::string_view value) {
            hpack_encode_integer(output, value.size(), 7);
            if (!value.empty()) {
                output.append(value.data(), value.size());
            }
        }
    }

    void hpack_encode_integer(core::text::string &output, std::size_t value, const unsigned prefix, const unsigned flags) {
        if (prefix == 0 || prefix > 8) {
            return;
        }
        const auto max_prefix = (1u << prefix) - 1u;
        if (value < max_prefix) {
            output += static_cast<char>(flags | value);
            return;
        }
        output += static_cast<char>(flags | max_prefix);
        value -= max_prefix;
        while (value >= 128) {
            output += static_cast<char>((value & 127u) | 128u);
            value >>= 7;
        }
        output += static_cast<char>(value);
    }

    void hpack_encoder::peer_table_size(std::size_t value) noexcept {
        if (value > 4096) {
            value = 4096;
        }
        if (value == capacity_) {
            return;
        }
        minimum_ = update_ && minimum_ < value ? minimum_ : value;
        capacity_ = value;
        table_.set_capacity(value);
        update_ = true;
    }

    core::text::string hpack_encoder::encode(const header_fields &fields) {
        core::text::string output;
        if (update_) {
            if (minimum_ < capacity_) {
                hpack_encode_integer(output, minimum_, 5, 0x20);
            }
            hpack_encode_integer(output, capacity_, 5, 0x20);
            update_ = false;
        }
        for (const auto &[name_, value]: fields) {
            auto name = name_;
            for (auto &ch: name) {
                if (ch >= 'A' && ch <= 'Z') {
                    ch = static_cast<char>(ch + ('a' - 'A'));
                }
            }
            const bool sensitive =
                name == "authorization" || name == "proxy-authorization" || name == "set-cookie" || name == "cookie";
            std::size_t name_index = 0;
            std::size_t exact_index = 0;
            for (std::size_t i = 1; i <= table_.size(); ++i) {
                if (const auto [entry_name, entry_value] = table_.at(i); entry_name == core::text::string_view{name}) {
                    if (name_index == 0) {
                        name_index = i;
                    }
                    if (entry_value == core::text::string_view{value}) {
                        exact_index = i;
                        break;
                    }
                }
            }
            if (exact_index != 0 && !sensitive) {
                hpack_encode_integer(output, exact_index, 7, 0x80);
                continue;
            }
            const bool index =
                !sensitive && capacity_ >= 32 && name.size() <= capacity_ - 32 && value.size() <= capacity_ - 32 - name.size();
            hpack_encode_integer(output, name_index, index ? 6u : 4u, index ? 0x40u : (sensitive ? 0x10u : 0u));
            if (name_index == 0) {
                append_string(output, name);
            }
            append_string(output, value);
            if (index) {
                table_.insert({utility::move(name), value}); // NOLINT
            }
        }
        return output;
    }
}
