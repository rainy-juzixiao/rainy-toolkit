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
#include <rainy/core/text/charconv.hpp>
#include <rainy/core/type_traits/limits.hpp>
#include <rainy/networking/http/sse.hpp>

namespace rainy::networking::http::sse {
    namespace {
        using core::text::string;
        using core::text::string_view;
        using events = core::collections::vector<event>;
        using milliseconds = std::chrono::milliseconds;

        constexpr string_view bom = "\xef\xbb\xbf";

        bool invalid_field(string_view value) {
            for (const char byte: value) {
                if (byte == '\r' || byte == '\n' || byte == '\0') {
                    return true;
                }
            }
            return false;
        }

        void append_field(string &wire, string_view name, string_view value) {
            wire.append(name);
            wire.append(": ");
            wire.append(value);
            wire.push_back('\n');
        }
    }

    string encode(const event &value, std::error_code &error) {
        if (invalid_field(value.type) || invalid_field(value.id) || value.retry.count() < 0) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }

        error.clear();
        string wire;
        if (!value.type.empty()) {
            append_field(wire, "event", value.type);
        }
        if (!value.id.empty()) {
            append_field(wire, "id", value.id);
        }
        if (value.retry.count() > 0) {
            char digits[utility::numeric_limits<milliseconds::rep>::digits10 + 1];
            const auto converted = core::text::to_chars(digits, digits + sizeof(digits), value.retry.count());
            append_field(wire, "retry", {digits, static_cast<std::size_t>(converted.ptr - digits)});
        }
        if (!value.data.empty()) {
            string_view remaining = value.data;
            for (;;) {
                const auto newline = remaining.find('\n');
                append_field(wire, "data", remaining.substr(0, newline));
                if (newline == string_view::npos) {
                    break;
                }
                remaining = remaining.substr(newline + 1);
            }
        }
        wire.push_back('\n');
        return wire;
    }

    struct decoder::state {
        explicit state(std::size_t limit) : limit(limit) {
        }

        void complete_line(events &out) {
            if (line.empty()) {
                if (!pending.data.empty()) {
                    pending.data.pop_back();
                    out.push_back(
                        event{pending.type.empty() ? string{"message"} : pending.type, pending.data, pending.id, pending.retry});
                }
                pending.type.clear();
                pending.data.clear();
                size = 0;
                return;
            }

            const string_view text = line;
            const auto colon = text.find(':');
            const auto field = text.substr(0, colon);
            auto value = text.substr(colon == string_view::npos ? text.size() : colon + 1);
            if (!value.empty() && value.front() == ' ') {
                value = value.substr(1);
            }
            if (field == "data") {
                pending.data.append(value);
                pending.data.push_back('\n');
            } else if (field == "event") {
                pending.type.assign(value);
            } else if (field == "id" && value.find('\0') == string_view::npos) {
                pending.id.assign(value);
            } else if (field == "retry" && !value.empty()) {
                milliseconds::rep delay{};
                const auto parsed = core::text::from_chars(value.data(), value.data() + value.size(), delay);
                if (value.front() >= '0' && value.front() <= '9' && parsed.ptr == value.data() + value.size() &&
                    parsed.ec == std::errc{}) {
                    pending.retry = milliseconds{delay};
                }
            }
            line.clear();
        }

        void consume(char byte, events &out) {
            const bool skip_lf = after_cr;
            after_cr = byte == '\r';
            if (skip_lf && byte == '\n') {
                return;
            }
            if (after_cr || byte == '\n') {
                complete_line(out);
            } else if (size == limit) {
                exceeded = true;
            } else {
                line.push_back(byte);
                ++size;
            }
        }

        const std::size_t limit;
        std::size_t size = 0;
        std::size_t bom_bytes = 0;
        bool at_start = true;
        bool after_cr = false;
        bool exceeded = false;
        string line;
        event pending;
    };

    decoder::decoder(std::size_t max_event_size) : state_(core::memory::make_nebula<state>(max_event_size)) {
    }

    decoder::~decoder() = default;

    void decoder::feed(string_view bytes, events &out, std::error_code &error) {
        auto &stream = *state_;
        for (const char byte: bytes) {
            if (stream.exceeded) {
                break;
            }
            if (stream.at_start) {
                if (byte == bom[stream.bom_bytes]) {
                    ++stream.bom_bytes;
                    stream.at_start = stream.bom_bytes != bom.size();
                    continue;
                }
                stream.at_start = false;
                for (std::size_t index = 0; index < stream.bom_bytes && !stream.exceeded; ++index) {
                    stream.consume(bom[index], out);
                }
            }
            if (!stream.exceeded) {
                stream.consume(byte, out);
            }
        }
        error = stream.exceeded ? std::make_error_code(std::errc::message_size) : std::error_code{};
    }

    void decoder::finish() noexcept {
        auto &stream = *state_;
        stream.line.clear();
        stream.pending.type.clear();
        stream.pending.data.clear();
        stream.size = 0;
        stream.after_cr = false;
        stream.at_start = false;
    }

    string_view decoder::last_event_id() const noexcept {
        return state_->pending.id;
    }

    void decoder::reset() noexcept {
        finish();
        auto &stream = *state_;
        stream.pending.id.clear();
        stream.pending.retry = milliseconds{0};
        stream.bom_bytes = 0;
        stream.at_start = true;
        stream.exceeded = false;
    }
}
