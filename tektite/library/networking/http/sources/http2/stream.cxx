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
#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/networking/http/implements/http2/stream.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::http2 {
    namespace {
        bool connection_specific(const core::text::string_view name) noexcept {
            return name == "connection" || name == "keep-alive" || name == "proxy-connection" || name == "transfer-encoding" ||
                   name == "upgrade";
        }

        bool regular_field(const core::text::string_view name, const core::text::string_view value) noexcept {
            if (!implements::is_token(name) || connection_specific(name) ||
                (name == "te" && !implements::ascii_iequals(value, "trailers"))) {
                return false;
            }
            for (const char ch: name) {
                if (ch >= 'A' && ch <= 'Z') {
                    return false;
                }
            }
            return implements::is_field_value(value) &&
                   (value.empty() || (value.front() != ' ' && value.front() != '\t' && value.back() != ' ' && value.back() != '\t'));
        }

        bool append_regular_fields(const header_fields &source, header_fields &fields, const bool request_message,
                                   const bool preserve_response_length = false) {
            for (const auto &[name_, value]: source) {
                core::text::string name = name_;
                for (auto &ch: name) {
                    if (ch >= 'A' && ch <= 'Z') {
                        ch = static_cast<char>(ch + ('a' - 'A'));
                    }
                }
                if (connection_specific(name) || implements::has_connection_option(source, name) ||
                    (request_message && name == "host") ||
                    (!request_message && (name == "te" || (!preserve_response_length && name == "content-length")))) {
                    continue;
                }
                if (!regular_field(name, value)) {
                    return false;
                }
                fields.push_back({utility::move(name), value}); // NOLINT
            }
            return true;
        }

        core::text::string authority(const request_target &target) {
            auto host = target.host();
            if (host.find(':') != core::text::string::npos && host.front() != '[') {
                host = "[" + host + "]";
            }
            if (target.port()) {
                host += ':';
                host += implements::decimal_string(*target.port());
            }
            return host;
        }

        bool split_path(const core::text::string_view path, request_target &target, const core::text::string_view method) {
            if (path == "*" && method == "OPTIONS") {
                target.form(request_target_form::asterisk).path("*");
                return true;
            }
            if (path.empty() || path.front() != '/' || !implements::is_target_text(path)) {
                return false;
            }
            const auto query = path.find('?');
            target.path(path.substr(0, query));
            if (query != core::text::string_view::npos) {
                target.query(path.substr(query + 1));
            }
            return true;
        }

        bool set_once(const core::text::string *&target, const core::text::string &value) noexcept {
            if (target != nullptr) {
                return false;
            }
            target = &value;
            return true;
        }
    }

    bool stream::can_send() const noexcept {
        return state == stream_state::open || state == stream_state::half_closed_remote;
    }

    bool stream::can_receive() const noexcept {
        return state == stream_state::open || state == stream_state::half_closed_local;
    }

    void stream::close_local() noexcept {
        state = state == stream_state::open ? stream_state::half_closed_local : stream_state::closed;
    }

    void stream::close_remote() noexcept {
        state = state == stream_state::open ? stream_state::half_closed_remote : stream_state::closed;
    }

    bool encode_request_fields(const request &message, header_fields &fields) {
        const auto &target = message.target();
        const auto &method = message.method();
        if (!implements::is_token(method) || target.host().empty()) {
            return false;
        }
        auto host = authority(target);
        for (const auto &[name, value]: message.headers()) {
            if (implements::ascii_iequals(name, "host") && !implements::ascii_iequals(value, host)) {
                return false;
            }
        }
        fields.push_back({":method", method}); // NOLINT
        fields.push_back({":authority", utility::move(host)}); // NOLINT
        if (method == "CONNECT") {
            if (!target.port()) {
                return false;
            }
        } else {
            auto path = target.path();
            if (path.empty()) {
                path = "/";
            }
            if (!target.query().empty()) {
                path += '?';
                path += target.query();
            }
            if (request_target checked;
                (target.scheme() != "http" && target.scheme() != "https") || !split_path(path, checked, method)) {
                return false;
            }
            fields.push_back({":scheme", target.scheme()}); // NOLINT
            fields.push_back({":path", utility::move(path)}); // NOLINT
        }
        return append_regular_fields(message.headers(), fields, true) && valid_content_length(fields, message.body().size(), true);
    }

    bool encode_connect_fields(const request_target &target, core::text::string_view protocol,
                               const header_fields &headers, header_fields &fields) {
        if (!implements::is_token(protocol)) {
            return false;
        }
        request message{"GET", target, http_version::http_2};
        message.headers(headers);
        if (!encode_request_fields(message, fields)) {
            return false;
        }
        fields[0].value = "CONNECT";
        fields.insert(fields.begin() + 1, header_field{":protocol", core::text::string(protocol)});
        return true;
    }

    bool decode_request_fields(const header_fields &fields, request &message, core::text::string *protocol) {
        const core::text::string *method = nullptr;
        const core::text::string *scheme = nullptr;
        const core::text::string *path = nullptr;
        const core::text::string *address = nullptr;
        const core::text::string *host = nullptr;
        const core::text::string *extended = nullptr;
        header_fields regular;
        for (const auto &field: fields) {
            if (field.name.empty()) {
                return false;
            }
            if (field.name.front() == ':') {
                if (!regular.empty()) {
                    return false;
                }
                if (field.name == ":method") {
                    if (!set_once(method, field.value)) {
                        return false;
                    }
                } else if (field.name == ":scheme") {
                    if (!set_once(scheme, field.value)) {
                        return false;
                    }
                } else if (field.name == ":path") {
                    if (!set_once(path, field.value)) {
                        return false;
                    }
                } else if (field.name == ":protocol") {
                    if (!set_once(extended, field.value)) {
                        return false;
                    }
                } else if (field.name == ":authority") {
                    if (!set_once(address, field.value)) {
                        return false;
                    }
                } else {
                    return false;
                }
            } else {
                if (!regular_field(field.name, field.value) || (field.name == "host" && !set_once(host, field.value))) {
                    return false;
                }
                regular.push_back(field);
            }
        }
        if (!method || !implements::is_token(*method) || (!address && !host) ||
            (address && host && !implements::ascii_iequals(*address, *host))) {
            return false;
        }
        request_target target;
        if (std::error_code error;
            !implements::parse_authority(address ? *address : *host, target, error) || (target.port() && *target.port() == 0)) {
            return false;
        }
        if (extended && (*method != "CONNECT" || !protocol || !address || !implements::is_token(*extended))) {
            return false;
        }
        if (*method == "CONNECT" && !extended) {
            if (scheme || path || !address || !target.port()) {
                return false;
            }
            target.form(request_target_form::authority);
        } else {
            if (!scheme || (*scheme != "http" && *scheme != "https") || !path || !split_path(*path, target, *method)) {
                return false;
            }
            target.scheme(*scheme);
        }
        message = request{*method, utility::move(target), http_version::http_2};
        message.headers(utility::move(regular));
        if (extended) {
            *protocol = *extended;
        }
        return true;
    }

    bool encode_response_fields(const response &message, header_fields &fields, bool preserve_length) {
        const auto status = static_cast<unsigned>(message.status());
        if (status < 100 || status > 599 || status == 101) {
            return false;
        }
        fields.push_back({":status", implements::decimal_string(status)}); // NOLINT
        return append_regular_fields(message.headers(), fields, false, preserve_length);
    }

    bool decode_response_fields(const header_fields &fields, response &message) {
        std::size_t status{};
        header_fields normal;
        for (const auto &field: fields) {
            if (field.name == ":status") {
                if (status || !normal.empty() || field.value.size() != 3 || !implements::parse_decimal(field.value, status) ||
                    status < 100 || status > 599) {
                    return false;
                }
            } else {
                if (field.name == "te" || !regular_field(field.name, field.value)) {
                    return false;
                }
                normal.push_back(field);
            }
        }
        if (status == 0) {
            return false;
        }
        message = response{static_cast<http_code>(status), http_version::http_2};
        message.headers(utility::move(normal));
        return true;
    }

    bool valid_trailers(const header_fields &fields) noexcept {
        for (const auto &[name, value]: fields) {
            if (!regular_field(name, value) || name == "content-length" || name == "host" || name == "te") {
                return false;
            }
        }
        return true;
    }

    bool valid_content_length(const header_fields &fields, const std::size_t length, const bool body_allowed) noexcept {
        bool seen = false;
        for (const auto &[name, value]: fields) {
            if (name != "content-length") {
                continue;
            }
            if (std::size_t expected{}; seen || !implements::parse_decimal(value, expected) || (body_allowed && expected != length)) {
                return false;
            }
            seen = true;
        }
        return body_allowed || length == 0;
    }
}
