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
#include <rainy/core/text/charconv.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <rainy/networking/http/implements/http1/core.hpp>

namespace rainy::networking::http::implements {
    core::text::string decimal_string(const std::size_t value) {
        char buffer[sizeof(std::size_t) * 3 + 1];
        const auto result = core::text::to_chars(buffer, buffer + sizeof(buffer), value);
        core::text::string number;
        if (result) {
            number.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
        }
        return number;
    }

    bool append_chunked_body(core::text::string &wire, const core::text::string_view body) {
        if (!body.empty()) {
            char buffer[sizeof(std::size_t) * 2];
            const auto result = core::text::to_chars(buffer, buffer + sizeof(buffer), body.size(), 16);
            if (!result) {
                return false;
            }
            wire.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
            wire += "\r\n";
            wire.append(body.data(), body.size());
            wire += "\r\n";
        }
        wire += "0\r\n\r\n";
        return true;
    }

    bool is_token(const core::text::string_view value) noexcept {
        if (value.empty()) {
            return false;
        }
        return core::algorithm::all_of(value.begin(), value.end(), [](const auto ch) {
            if ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) {
                return true;
            }
            switch (ch) {
                case '!':
                case '#':
                case '$':
                case '%':
                case '&':
                case '\'':
                case '*':
                case '+':
                case '-':
                case '.':
                case '^':
                case '_':
                case '`':
                case '|':
                case '~':
                    return true;
                default:
                    return false;
            }
        });
    }

    bool is_field_value(const core::text::string_view value) noexcept {
        return core::algorithm::all_of(value.begin(), value.end(), [](const auto ch) {
            const auto octet = static_cast<unsigned char>(ch);
            return (octet >= 0x20 || octet == '\t') && octet != 0x7f;
        });
    }

}

namespace rainy::networking::http::http1 {
    static core::text::string encode_request_wire(const request &message, std::error_code &error, bool head_only) {
        error.clear();
        if (message.version() != http_version::http_1_0 && message.version() != http_version::http_1_1) {
            error = std::make_error_code(std::errc::protocol_not_supported);
            return {};
        }
        if (!implements::is_token(message.method()) || !implements::is_target_text(message.target().host()) ||
            message.target().host().find('@') != core::text::string::npos ||
            message.target().host().find('/') != core::text::string::npos ||
            message.target().host().find('?') != core::text::string::npos || !implements::is_target_text(message.target().path()) ||
            !implements::is_target_text(message.target().query()) ||
            message.target().path().find('?') != core::text::string::npos) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        const auto form = message.target().form();
        if ((form == request_target_form::authority && message.method() != "CONNECT") ||
            (form == request_target_form::asterisk && message.method() != "OPTIONS") ||
            (form == request_target_form::absolute &&
             (!implements::is_scheme(message.target().scheme()) ||
              ((message.target().scheme().to_lower_copy() == "http" || message.target().scheme().to_lower_copy() == "https") &&
               message.target().host().empty()))) ||
            (form == request_target_form::absolute && !message.target().host().empty() && !message.target().path().empty() &&
             message.target().path().front() != '/') ||
            (message.target().host().empty() && message.target().port())) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }

        core::text::string authority;
        if (message.target().host().find(':') != core::text::string::npos && message.target().host().front() != '[') {
            authority += '[';
            authority += message.target().host();
            authority += ']';
        } else {
            authority = message.target().host();
        }
        if (message.target().port()) {
            authority += ':';
            authority += implements::decimal_string(*message.target().port());
        }

        core::text::string wire = message.method();
        wire += ' ';
        if (message.method() == "CONNECT") {
            if (form == request_target_form::absolute || form == request_target_form::asterisk || !message.target().port() ||
                !message.target().path().empty() || !message.target().query().empty() || !message.body().empty()) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            wire += authority;
        } else if (form == request_target_form::asterisk || (message.method() == "OPTIONS" && message.target().path() == "*")) {
            if ((!message.target().path().empty() && message.target().path() != "*") || !message.target().query().empty()) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            wire += '*';
        } else if (form == request_target_form::absolute) {
            wire += message.target().scheme();
            wire += ':';
            if (!message.target().host().empty()) {
                wire += "//";
                wire += authority;
            }
            wire += message.target().path();
            if (!message.target().query().empty()) {
                wire += '?';
                wire += message.target().query();
            }
        } else {
            if (!message.target().path().empty() && message.target().path().front() != '/') {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            if (message.target().path().empty()) {
                wire += '/';
            } else {
                wire += message.target().path();
            }
            if (!message.target().query().empty()) {
                wire += '?';
                wire += message.target().query();
            }
        }
        wire += message.version() == http_version::http_1_0 ? " HTTP/1.0\r\n" : " HTTP/1.1\r\n";

        bool has_host = false;
        bool seen_host = false;
        bool has_length = false;
        bool chunked = false;
        const auto body_length = implements::decimal_string(message.body().size());
        for (const auto &[name_, value]: message.headers()) {
            const auto name = name_.to_lower_copy();
            if (!implements::is_token(name) || !implements::is_field_value(value)) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            if (name == "transfer-encoding") {
                if (chunked || message.method() == "CONNECT" || message.version() != http_version::http_1_1 ||
                    value.to_lower_copy() != "chunked") {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                chunked = true;
            }
            if (name == "host") {
                if (seen_host) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                seen_host = true;
                if (value.to_lower_copy() != authority.to_lower_copy()) {
                    if (form == request_target_form::absolute) {
                        continue;
                    }
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                has_host = true;
            }
            if (name == "content-length") {
                if (has_length || value != body_length.c_str()) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                has_length = true;
            }
            wire += name_;
            wire += ": ";
            wire += value;
            wire += "\r\n";
        }
        if (chunked && has_length) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        if (!has_host) {
            wire += "Host: ";
            wire += authority;
            wire += "\r\n";
        }
        if (!has_length && !chunked && !message.body().empty()) {
            wire += "Content-Length: ";
            wire.append(body_length.data(), body_length.size());
            wire += "\r\n";
        }
        wire += "\r\n";
        if (head_only) {
            return wire;
        }
        if (chunked) {
            if (!implements::append_chunked_body(wire, {message.body().data(), message.body().size()})) {
                error = std::make_error_code(std::errc::io_error);
                return {};
            }
        } else {
            wire += message.body();
        }
        return wire;
    }

    core::text::string encode_request(const request &message, std::error_code &error) {
        return encode_request_wire(message, error, false);
    }

    core::text::string encode_request_head(const request &message, std::error_code &error) {
        return encode_request_wire(message, error, true);
    }

    static core::text::string encode_response_wire(const response &message, core::text::string_view request_method,
                                                   std::error_code &error, bool head_only) {
        error.clear();
        if (message.version() != http_version::http_1_0 && message.version() != http_version::http_1_1) {
            error = std::make_error_code(std::errc::protocol_not_supported);
            return {};
        }
        const auto status = static_cast<unsigned int>(message.status());
        const bool head_response = request_method == "HEAD";
        const bool tunnel = request_method == "CONNECT" && status >= 200 && status < 300;
        if (status < 100 || status > 599 || (status < 200 && !message.body().empty()) ||
            ((status == 204 || status == 205 || status == 304 || tunnel) && !message.body().empty())) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }

        core::text::string wire = message.version() == http_version::http_1_0 ? "HTTP/1.0 " : "HTTP/1.1 ";
        wire += implements::decimal_string(status);
        wire += ' ';
        const auto reason = http_code_to_msg(message.status());
        if (!reason.empty()) {
            wire.append(reason.data(), reason.size());
        }
        wire += "\r\n";

        bool has_length = false;
        bool chunked = false;
        const auto body_length = implements::decimal_string(message.body().size());
        for (const auto &[name_, value]: message.headers()) {
            const auto name = name_.to_lower_copy();
            if (!implements::is_token(name) || !implements::is_field_value(value)) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            if (name == "transfer-encoding") {
                if (chunked || message.version() != http_version::http_1_1 || value.to_lower_copy() != "chunked" ||
                    status < 200 || status == 204 || status == 205 || tunnel) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                chunked = true;
            }
            if (name == "content-length") {
                if (std::size_t declared_length{};
                    has_length || status < 200 || status == 204 || tunnel ||
                    !implements::parse_decimal({value.data(), value.size()}, declared_length) ||
                    ((!head_response && status != 304) && !head_only && declared_length != message.body().size()) ||
                    ((head_response || status == 304) && !message.body().empty() && declared_length != message.body().size())) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                has_length = true;
            }
            wire += name_;
            wire += ": ";
            wire += value;
            wire += "\r\n";
        }
        if (chunked && has_length) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        if (!head_only && !has_length && !chunked && !tunnel && status >= 200 && status != 204 && status != 304 &&
            (!head_response || !message.body().empty())) {
            wire += "Content-Length: ";
            wire.append(body_length.data(), body_length.size());
            wire += "\r\n";
        }
        wire += "\r\n";
        if (head_only || head_response || tunnel || status == 304) {
            return wire;
        }
        if (chunked) {
            if (!implements::append_chunked_body(wire, {message.body().data(), message.body().size()})) {
                error = std::make_error_code(std::errc::io_error);
                return {};
            }
        } else {
            wire += message.body();
        }
        return wire;
    }

    core::text::string encode_response(const response &message, std::error_code &error) {
        return encode_response_wire(message, {}, error, false);
    }

    core::text::string encode_response(const response &message, core::text::string_view method, std::error_code &error) {
        return encode_response_wire(message, method, error, false);
    }

    core::text::string encode_response_head(const response &message, core::text::string_view method, std::error_code &error) {
        return encode_response_wire(message, method, error, true);
    }

}
