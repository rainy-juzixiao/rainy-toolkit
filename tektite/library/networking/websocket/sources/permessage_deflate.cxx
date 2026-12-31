/*
 * Copyright 2027 rainy-juzixiao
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
#include <rainy/networking/websocket/implements/permessage_deflate.hpp>
#if RAINY_HAS_COMPRESSION
#include <rainy/networking/http/implements/compression.hpp>
#endif

namespace rainy::networking::websocket::implements {
    namespace {
        rain_fn lower_ascii(const char ch) noexcept -> char {
            return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
        }

        rain_fn equal_folded(const core::text::string_view left, const core::text::string_view right) noexcept -> bool {
            if (left.size() != right.size()) {
                return false;
            }
            for (std::size_t i = 0; i < left.size(); ++i) {
                if (lower_ascii(left[i]) != lower_ascii(right[i])) {
                    return false;
                }
            }
            return true;
        }

        rain_fn trim_ows(const core::text::string_view value) noexcept -> core::text::string_view {
            std::size_t first = 0;
            std::size_t last = value.size();
            while (first < last && (value[first] == ' ' || value[first] == '\t')) {
                ++first;
            }
            while (last > first && (value[last - 1] == ' ' || value[last - 1] == '\t')) {
                --last;
            }
            return value.substr(first, last - first);
        }

        rain_fn is_token(const core::text::string_view value) noexcept -> bool {
            if (value.empty()) {
                return false;
            }
            constexpr core::text::string_view symbols{"!#$%&'*+-.^`_|~"};
            for (const char ch: value) {
                if ((ch < '0' || ch > '9') && (lower_ascii(ch) < 'a' || lower_ascii(ch) > 'z') &&
                    symbols.find(ch) == core::text::string_view::npos) {
                    return false;
                }
            }
            return true;
        }

        struct parsed_offer {
            bool valid{false};
            bool permessage_deflate{false};
        };

        rain_fn parse_offer(core::text::string_view entry) -> parsed_offer {
            parsed_offer result;
            entry = trim_ows(entry);
            if (entry.empty()) {
                return result;
            }
            const auto semicolon = entry.find(';');
            const auto name = trim_ows(entry.substr(0, semicolon));
            if (!is_token(name)) {
                return result;
            }
            result.permessage_deflate = equal_folded(name, "permessage-deflate");
            bool client_no_context_takeover = false;
            bool server_no_context_takeover = false;
            if (semicolon != core::text::string_view::npos) {
                auto parameters = entry.substr(semicolon + 1);
                for (;;) {
                    const auto next = parameters.find(';');
                    const auto parameter = trim_ows(parameters.substr(0, next));
                    if (parameter.empty() || parameter.find('=') != core::text::string_view::npos || !is_token(parameter)) {
                        return result;
                    }
                    if (equal_folded(parameter, "client_no_context_takeover")) {
                        if (client_no_context_takeover) {
                            return result;
                        }
                        client_no_context_takeover = true;
                    } else if (equal_folded(parameter, "server_no_context_takeover")) {
                        if (server_no_context_takeover) {
                            return result;
                        }
                        server_no_context_takeover = true;
                    } else {
                        return result;
                    }
                    if (next == core::text::string_view::npos) {
                        break;
                    }
                    parameters = parameters.substr(next + 1);
                }
            }
            result.valid = result.permessage_deflate && client_no_context_takeover && server_no_context_takeover;
            return result;
        }

        struct extension_scan {
            std::size_t offers{0};
            std::size_t valid_deflate{0};
            bool present{false};
        };

        rain_fn scan_extensions(const http::header_fields &fields) -> extension_scan {
            extension_scan result;
            for (const auto &field: fields) {
                if (!equal_folded(field.name, "Sec-WebSocket-Extensions")) {
                    continue;
                }
                result.present = true;
                auto value = core::text::string_view{field.value};
                for (;;) {
                    const auto comma = value.find(',');
                    ++result.offers;
                    if (parse_offer(value.substr(0, comma)).valid) {
                        ++result.valid_deflate;
                    }
                    if (comma == core::text::string_view::npos) {
                        break;
                    }
                    value = value.substr(comma + 1);
                }
            }
            return result;
        }
    }

    rain_fn permessage_deflate_response() -> core::text::string_view {
        return "permessage-deflate; client_no_context_takeover; server_no_context_takeover";
    }

    rain_fn append_permessage_deflate_offer(const client_options &options, http::header_fields &fields) -> void {
#if RAINY_HAS_COMPRESSION
        if (options.enable_permessage_deflate) {
            fields.push_back({"Sec-WebSocket-Extensions", permessage_deflate_response()});
        }
#else
        static_cast<void>(options);
        static_cast<void>(fields);
#endif
    }

    rain_fn server_accepts_permessage_deflate(const http::header_fields &fields, const bool enabled) -> bool {
        static_cast<void>(enabled);
#if RAINY_HAS_COMPRESSION
        if (!enabled) {
            return false;
        }
        const auto scanned = scan_extensions(fields);
        return scanned.present && scanned.offers == 1 && scanned.valid_deflate == 1;
#else
        static_cast<void>(fields);
        return false;
#endif
    }

    rain_fn client_accepts_permessage_deflate(const http::header_fields &fields, const bool offered, bool &accepted) -> bool {
        accepted = false;
        const auto scanned = scan_extensions(fields);
#if RAINY_HAS_COMPRESSION
        if (offered) {
            if (!scanned.present) {
                return true;
            }
            if (scanned.offers != 1 || scanned.valid_deflate != 1) {
                return false;
            }
            accepted = true;
            return true;
        }
#else
        static_cast<void>(offered);
#endif
        return !scanned.present;
    }

#if RAINY_HAS_COMPRESSION
    permessage_deflate_encoder::permessage_deflate_encoder() noexcept : stream_{}, error_{} {
    }

    rain_fn permessage_deflate_encoder::compress(const core::text::string_view input, core::text::string &output) -> std::error_code {
        output.clear();
        if (error_) {
            return error_;
        }
        if (!stream_.ready()) {
            error_ = stream_.error();
            if (!error_) {
                error_ = std::make_error_code(std::errc::io_error);
            }
            return error_;
        }
        core::text::string bytes;
        http::body_sink sink = [&bytes](const core::text::string_view part) -> std::error_code {
            bytes.append(part.data(), part.size());
            return {};
        };
        if (const auto write_error = stream_.write(input, sink, true)) {
            error_ = write_error;
            return error_;
        }
        if (bytes.size() < 4) {
            error_ = std::make_error_code(std::errc::protocol_error);
            return error_;
        }
        const auto *tail = reinterpret_cast<const unsigned char *>(bytes.data() + bytes.size() - 4);
        if (tail[0] != 0 || tail[1] != 0 || tail[2] != 0xff || tail[3] != 0xff) {
            error_ = std::make_error_code(std::errc::protocol_error);
            return error_;
        }
        bytes.erase(bytes.size() - 4, 4);
        if (const auto reset_error = stream_.reset()) {
            error_ = reset_error;
            return error_;
        }
        output = utility::move(bytes);
        return {};
    }

    rain_fn permessage_deflate_encoder::ready() const noexcept -> bool {
        return !error_ && stream_.ready();
    }

    rain_fn permessage_deflate_encoder::error() const noexcept -> std::error_code {
        return error_;
    }

    permessage_deflate_decoder::permessage_deflate_decoder() noexcept : stream_{}, error_{} {
    }

    rain_fn permessage_deflate_decoder::decompress(const core::text::string_view input, core::text::string &output,
                                                   const std::size_t limit) -> std::error_code {
        output.clear();
        if (error_) {
            return error_;
        }
        if (!stream_.ready()) {
            error_ = stream_.error();
            if (!error_) {
                error_ = std::make_error_code(std::errc::io_error);
            }
            return error_;
        }
        core::text::string bytes;
        http::body_sink sink = [&bytes](const core::text::string_view part) -> std::error_code {
            bytes.append(part.data(), part.size());
            return {};
        };
        std::size_t total = 0;
        const auto effective_limit = limit == 0 ? std::size_t{1} : limit;
        if (const auto write_error = stream_.write(input, sink, effective_limit, total)) {
            error_ = write_error == std::errc::message_size ? write_error : std::make_error_code(std::errc::protocol_error);
            return error_;
        }
        // RFC 7692 removes the four length octets of the final empty stored block.
        // The inflater must already be waiting for those octets, not more payload.
        constexpr core::text::string_view suffix{"\x00\x00\xff\xff", 4};
        if (!stream_.at_sync_point() || stream_.write(suffix, sink, effective_limit, total)) {
            error_ = std::make_error_code(std::errc::protocol_error);
            return error_;
        }
        if (bytes.size() > limit) {
            error_ = std::make_error_code(std::errc::message_size);
            return error_;
        }
        if (const auto reset_error = stream_.reset()) {
            error_ = reset_error;
            return error_;
        }
        output = utility::move(bytes);
        return {};
    }

    rain_fn permessage_deflate_decoder::ready() const noexcept -> bool {
        return !error_ && stream_.ready();
    }

    rain_fn permessage_deflate_decoder::error() const noexcept -> std::error_code {
        return error_;
    }
#endif
}
