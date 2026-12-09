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
#include <rainy/core/algorithm/basic_algorithm.hpp>
#include <rainy/core/meta/enumeration.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::implements {
    bool ascii_iequals(const core::text::string_view left, const core::text::string_view right) noexcept {
        return core::algorithm::equal(left.begin(), left.end(), right.begin(), right.end(), core::meta::case_insensitive);
    }

    bool parse_decimal(const core::text::string_view text, std::size_t &value) noexcept {
        if (text.empty()) {
            return false;
        }
        const auto result = core::text::from_chars(text.data(), text.data() + text.size(), value);
        return result && result.ptr == text.data() + text.size();
    }

    bool is_scheme(const core::text::string_view value) noexcept {
        if (value.empty()) {
            return false;
        }
        const auto first = value.front();
        if (const bool first_is_alpha = (first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z'); !first_is_alpha) {
            return false;
        }
        return core::algorithm::all_of(value.begin(), value.end(), [](const auto ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '-' ||
                   ch == '.';
        });
    }

    bool parse_authority(core::text::string_view text, request_target &target, std::error_code &error) {
        if (text.empty() || !is_target_text(text) || text.find('@') != core::text::string_view::npos) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if (text.front() == '[') {
            const auto close = text.find(']');
            if (close == core::text::string_view::npos) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            target.host(text.substr(1, close - 1));
            text = text.substr(close + 1);
        } else {
            const auto colon = text.find(':');
            target.host(text.substr(0, colon));
            text = colon == core::text::string_view::npos ? core::text::string_view{} : text.substr(colon);
        }
        if (target.host().empty() || target.host().find('/') != core::text::string::npos ||
            target.host().find('?') != core::text::string::npos) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if (!text.empty()) {
            std::size_t port{};
            if (text.front() != ':' || !parse_decimal(text.substr(1), port) || port > 65535) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            target.port(static_cast<unsigned short>(port));
        }
        return true;
    }

    bool is_target_text(const core::text::string_view value) noexcept {
        return core::algorithm::all_of(value.begin(), value.end(), [](const auto ch) {
            const auto octet = static_cast<unsigned char>(ch);
            return octet > 0x20 && octet < 0x7f && ch != '#';
        });
    }
}

namespace rainy::networking::http {
    request_target parse_url(core::text::string_view text, std::error_code &error) {
        using core::text::string_view;
        error = std::make_error_code(std::errc::invalid_argument);
        text = text.substr(0, text.find('#'));
        if (text.empty() || !implements::is_target_text(text) || text.find('\\') != string_view::npos) {
            return {};
        }

        request_target target;
        if (text.front() != '/') {
            const auto separator = text.find(':');
            if (separator == string_view::npos || !implements::is_scheme(text.substr(0, separator))) {
                return {};
            }
            const auto raw_scheme = text.substr(0, separator);
            string_view scheme;
            if (implements::ascii_iequals(raw_scheme, "http")) {
                scheme = "http";
            } else if (implements::ascii_iequals(raw_scheme, "https")) {
                scheme = "https";
            } else {
                error = std::make_error_code(std::errc::protocol_not_supported);
                return {};
            }
            text = text.substr(separator + 1);
            if (text.substr(0, 2) != "//") {
                return {};
            }
            text = text.substr(2);
            const auto authority_end = text.find_first_of("/?");
            const auto authority = text.substr(0, authority_end);
            if (!implements::parse_authority(authority, target, error) || (target.port() && *target.port() == 0)) {
                return {};
            }
            if (authority.front() != '[' && target.host().find_first_of("[]") != core::text::string::npos) {
                return {};
            }
            target.scheme(scheme).form(request_target_form::absolute);
            text = authority_end == string_view::npos ? string_view{} : text.substr(authority_end);
        } else if (text.substr(0, 2) == "//") {
            return {};
        }

        const auto query_start = text.find('?');
        const auto path = text.substr(0, query_start);
        target.path(path.empty() ? string_view{"/"} : path);
        if (query_start != string_view::npos) {
            target.query(text.substr(query_start + 1));
        }
        error.clear();
        return target;
    }
}
