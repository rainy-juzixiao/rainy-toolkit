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
#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::implements {
    bool has_connection_option(const header_fields &headers, const core::text::string_view option) {
        for (const auto &[name, value_]: headers) {
            if (name.to_lower_copy() != "connection") {
                continue;
            }
            const auto lower = value_.to_lower_copy();
            const auto value = core::text::string_view{lower.data(), lower.size()};
            std::size_t offset{};
            while (offset < value.size()) {
                const auto comma = value.find(',', offset);
                auto token = value.substr(offset, comma == core::text::string_view::npos ? comma : comma - offset);
                while (!token.empty() && (token.front() == ' ' || token.front() == '\t')) {
                    token = token.substr(1);
                }
                while (!token.empty() && (token.back() == ' ' || token.back() == '\t')) {
                    token = token.substr(0, token.size() - 1);
                }
                if (token == option) {
                    return true;
                }
                if (comma == core::text::string_view::npos) {
                    break;
                }
                offset = comma + 1;
            }
        }
        return false;
    }

    void decoded_chunked_headers(header_fields &headers, const std::size_t length) {
        header_fields decoded;
        for (const auto &field: headers) {
            if (field.name.to_lower_copy() != "transfer-encoding") {
                decoded.push_back(field);
            }
        }
        header_field content_length;
        content_length.name = "Content-Length";
        content_length.value = decimal_string(length);
        decoded.push_back(utility::move(content_length));
        headers.swap(decoded);
    }

    namespace {
        struct parsed_fields {
            header_fields headers;
            core::text::string host;
            bool has_host{};
            std::size_t length{};
            bool has_length{};
            bool has_transfer_encoding{};
            bool chunked{};
        };
    }

    static bool parse_fields(const core::text::string_view head, core::text::string_view &start, parsed_fields &fields, std::error_code &error) {
        error.clear();
        const auto first_end = head.find("\r\n");
        if (first_end == core::text::string_view::npos || head.size() < 4 || head.substr(head.size() - 4) != "\r\n\r\n") {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        start = head.substr(0, first_end);
        auto offset = first_end + 2;
        while (offset < head.size() - 2) {
            const auto end = head.find("\r\n", offset);
            if (end == core::text::string_view::npos || end == offset) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            const auto line = head.substr(offset, end - offset);
            const auto colon = line.find(':');
            if (colon == core::text::string_view::npos || colon == 0 || !is_token(line.substr(0, colon))) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            const auto name = line.substr(0, colon);
            auto value = line.substr(colon + 1);
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
                value = value.substr(1);
            }
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
                value = value.substr(0, value.size() - 1);
            }
            if (!is_field_value(value)) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            header_field field;
            field.name = core::text::string(name);
            field.value = core::text::string(value);
            const auto lower = field.name.to_lower_copy();
            if (lower == "transfer-encoding") {
                if (fields.has_transfer_encoding) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return false;
                }
                fields.has_transfer_encoding = true;
                fields.chunked = field.value.to_lower_copy() == "chunked";
            }
            if (lower == "content-length") {
                if (fields.has_length || !parse_decimal(value, fields.length)) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return false;
                }
                fields.has_length = true;
            }
            if (lower == "host") {
                if (fields.has_host) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return false;
                }
                fields.has_host = true;
                fields.host = core::text::string(value);
            }
            fields.headers.push_back(utility::move(field));
            offset = end + 2;
        }
        if (offset != head.size() - 2) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        return true;
    }

    static bool parse_version(const core::text::string_view text, http_version &version) noexcept {
        if (text == "HTTP/1.1") {
            version = http_version::http_1_1;
            return true;
        }
        if (text == "HTTP/1.0") {
            version = http_version::http_1_0;
            return true;
        }
        return false;
    }
}

namespace rainy::networking::http::http1 {
    bool parse_request_head(const core::text::string_view head, request &message, std::size_t &length, bool &chunked,
                            std::error_code &error) {
        implements::parsed_fields fields;
        core::text::string_view start;
        if (!implements::parse_fields(head, start, fields, error)) {
            return false;
        }
        const auto first_space = start.find(' ');
        const auto second_space = first_space == core::text::string_view::npos ? first_space : start.find(' ', first_space + 1);
        http_version version{};
        if (first_space == core::text::string_view::npos || second_space == core::text::string_view::npos ||
            !implements::is_token(start.substr(0, first_space)) || !implements::parse_version(start.substr(second_space + 1), version)) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if (fields.has_transfer_encoding && version == http_version::http_1_0) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if (fields.has_transfer_encoding && fields.has_length) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if (fields.has_transfer_encoding && !fields.chunked) {
            error = std::make_error_code(std::errc::protocol_not_supported);
            return false;
        }
        const auto method = start.substr(0, first_space);
        const auto target_text = start.substr(first_space + 1, second_space - first_space - 1);
        if (target_text.empty() || !implements::is_target_text(target_text) || (version == http_version::http_1_1 && !fields.has_host)) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        request_target target;
        if (method == "CONNECT") {
            if (!implements::parse_authority(target_text, target, error) || !target.port() || fields.chunked || fields.length != 0) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            target.form(request_target_form::authority);
        } else if (target_text == "*" && method == "OPTIONS") {
            target.form(request_target_form::asterisk);
            target.path("*");
            if (!fields.host.empty() && !implements::parse_authority({fields.host.data(), fields.host.size()}, target, error)) {
                return false;
            }
        } else if (target_text.front() == '/') {
            const auto query = target_text.find('?');
            target.path(target_text.substr(0, query));
            if (query != core::text::string_view::npos) {
                target.query(target_text.substr(query + 1));
            }
            if (!fields.host.empty() && !implements::parse_authority({fields.host.data(), fields.host.size()}, target, error)) {
                return false;
            }
        } else {
            const auto colon = target_text.find(':');
            if (colon == core::text::string_view::npos || !implements::is_scheme(target_text.substr(0, colon))) {
                error = std::make_error_code(std::errc::invalid_argument);
                return false;
            }
            target.form(request_target_form::absolute);
            target.scheme(target_text.substr(0, colon));
            auto rest = target_text.substr(colon + 1);
            if (rest.size() >= 2 && rest.substr(0, 2) == "//") {
                rest = rest.substr(2);
                const auto end = rest.find_first_of("/?");
                if (!implements::parse_authority(rest.substr(0, end), target, error)) {
                    return false;
                }
                rest = end == core::text::string_view::npos ? core::text::string_view{} : rest.substr(end);
            }
            const auto query = rest.find('?');
            target.path(rest.substr(0, query));
            if (query != core::text::string_view::npos) {
                target.query(rest.substr(query + 1));
            }
        }
        message.method(method);
        message.target(utility::move(target));
        message.version(version);
        message.headers(utility::move(fields.headers));
        length = fields.length;
        chunked = fields.chunked;
        return true;
    }

    bool parse_response_head(const core::text::string_view head, response &message, std::size_t &length, response_framing &framing,
                             const core::text::string_view request_method, std::error_code &error) {
        implements::parsed_fields fields;
        core::text::string_view start;
        if (!implements::parse_fields(head, start, fields, error)) {
            return false;
        }
        const auto first_space = start.find(' ');
        if (first_space == core::text::string_view::npos || start.size() < first_space + 5 ||
            start.substr(first_space + 4, 1) != " " || !implements::is_field_value(start.substr(first_space + 5))) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        http_version version{};
        std::size_t code{};
        if (!implements::parse_version(start.substr(0, first_space), version) ||
            !implements::parse_decimal(start.substr(first_space + 1, 3), code) ||
            code < 100 || code > 599) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        const bool tunnel = request_method == "CONNECT" && code >= 200 && code < 300;
        const bool no_body = request_method == "HEAD" || code < 200 || code == 204 || code == 205 || code == 304;
        if (!tunnel && fields.has_transfer_encoding && version == http_version::http_1_0) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if (!tunnel && fields.has_transfer_encoding && fields.has_length) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        if ((code < 200 || code == 204 || code == 205) &&
            (fields.has_transfer_encoding || (fields.has_length && fields.length != 0))) {
            error = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        message.version(version);
        message.status(static_cast<http_code>(code));
        message.headers(utility::move(fields.headers));
        length = fields.length;
        if (tunnel) {
            framing = response_framing::tunnel;
        } else if (no_body) {
            framing = response_framing::none;
        } else if (fields.chunked) {
            framing = response_framing::chunked;
        } else if (fields.has_transfer_encoding) {
            framing = response_framing::close_delimited;
        } else if (fields.has_length) {
            framing = response_framing::content_length;
        } else {
            framing = response_framing::close_delimited;
        }
        return true;
    }
}
