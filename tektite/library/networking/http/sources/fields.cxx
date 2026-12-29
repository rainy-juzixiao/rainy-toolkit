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
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <rainy/networking/http/response.hpp>

namespace rainy::networking::http {
    namespace {
        using core::text::string;
        using core::text::string_view;
        using implements::ascii_iequals;
        constexpr auto npos = string_view::npos;

        rain_fn alnum(char c) -> bool {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        }

        rain_fn hex(char c) -> int {
            if (c >= '0' && c <= '9') {
                return c - '0';
            }
            if (c >= 'a' && c <= 'f') {
                return c - 'a' + 10;
            }
            if (c >= 'A' && c <= 'F') {
                return c - 'A' + 10;
            }
            return -1;
        }

        rain_fn trim(string_view s) -> string_view {
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
                s.remove_prefix(1);
            }
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
                s.remove_suffix(1);
            }
            return s;
        }

        rain_fn take(string_view &s, char delimiter) -> string_view {
            auto pos = s.find(delimiter);
            auto part = s.substr(0, pos);
            s = pos == npos ? string_view{} : s.substr(pos + 1);
            return part;
        }

        rain_fn clean(string_view s) -> bool {
            for (unsigned char c: s) {
                if (c < 32 || c == 127) {
                    return false;
                }
            }
            return true;
        }

        rain_fn token(string_view s) -> bool {
            for (char c: s) {
                if (!alnum(c) && string_view{"!#$%&'*+-.^_`|~"}.find(c) == npos) {
                    return false;
                }
            }
            return !s.empty();
        }

        rain_fn require_field(bool ok) -> void {
            if (!ok) {
                throw core::exceptions::logic::logic_error("invalid HTTP field");
            }
        }

        rain_fn cookie_pair(string_view name, string_view value) -> string {
            require_field(token(name));
            for (unsigned char c: value) {
                require_field(c > 32 && c < 127 && c != '"' && c != ',' && c != ';' && c != '\\');
            }
            return string(name) + "=" + string(value);
        }

        rain_fn boundary_ok(string_view s) -> bool {
            if (s.empty() || s.size() > 70 || s.back() == ' ') {
                return false;
            }
            for (char c: s) {
                if (!alnum(c) && string_view{"'()+_,-./:=? "}.find(c) == npos) {
                    return false;
                }
            }
            return true;
        }

        // Parse semicolon parameters without splitting quoted filenames at embedded semicolons.
        rain_fn attributes(string_view text, string_view kind, header_fields &fields) -> bool {
            if (!ascii_iequals(trim(take(text, ';')), kind)) {
                return false;
            }
            while (!text.empty()) {
                auto eq = text.find('=');
                if (eq == npos) {
                    return false;
                }
                auto name = trim(text.substr(0, eq));
                if (!token(name)) {
                    return false;
                }
                for (auto &f: fields) {
                    if (ascii_iequals(f.name, name)) {
                        return false;
                    }
                }
                text = trim(text.substr(eq + 1));
                string value;
                if (!text.empty() && text.front() == '"') {
                    text.remove_prefix(1);
                    while (!text.empty() && text.front() != '"') {
                        if (text.front() == '\\') {
                            text.remove_prefix(1);
                        }
                        if (text.empty()) {
                            return false;
                        }
                        value.push_back(text.front());
                        text.remove_prefix(1);
                    }
                    if (text.empty()) {
                        return false;
                    }
                    text = trim(text.substr(1));
                    if (!text.empty()) {
                        if (text.front() != ';') {
                            return false;
                        }
                        text.remove_prefix(1);
                    }
                } else {
                    auto raw = trim(take(text, ';'));
                    if (!token(raw)) {
                        return false;
                    }
                    value = string(raw);
                }
                if (!clean(value)) {
                    return false;
                }
                fields.push_back({string(name), utility::move(value)});
            }
            return true;
        }

        rain_fn quote(string_view text) -> string {
            require_field(clean(text));
            string out{"\""};
            for (char c: text) {
                if (c == '"' || c == '\\') {
                    out.push_back('\\');
                }
                out.push_back(c);
            }
            out.push_back('"');
            return out;
        }

        rain_fn part_headers(string_view raw, form_part &part) -> bool {
            bool disposition = false, named = false;
            while (!raw.empty()) {
                auto pos = raw.find("\r\n");
                auto line = raw.substr(0, pos);
                raw = pos == npos ? string_view{} : raw.substr(pos + 2);
                if (line.find(':') == npos) {
                    return false;
                }
                auto name = take(line, ':');
                if (!token(name) || !clean(trim(line))) {
                    return false;
                }
                if (ascii_iequals(name, "Content-Disposition")) {
                    header_fields attrs;
                    if (disposition || !attributes(line, "form-data", attrs)) {
                        return false;
                    }
                    disposition = true;
                    for (auto &a: attrs) {
                        if (ascii_iequals(a.name, "name")) {
                            part.name = utility::move(a.value);
                            named = true;
                        }
                        if (ascii_iequals(a.name, "filename")) {
                            part.filename.emplace(utility::move(a.value));
                        }
                    }
                } else if (ascii_iequals(name, "Content-Type")) {
                    part.content_type = string(trim(line));
                }
            }
            return named;
        }

        rain_fn replace_type(header_fields &fields, string value) -> void {
            header_fields updated;
            for (auto &f: fields) {
                if (!ascii_iequals(f.name, "Content-Type")) {
                    updated.emplace_back(f);
                }
            }
            updated.push_back({"Content-Type", utility::move(value)});
            fields = utility::move(updated);
        }

        rain_fn first(parameter_values values) -> core::container::optional<string> {
            if (values.empty()) {
                return {};
            }
            return utility::move(values.front());
        }
    }

    rain_fn url_encode(string_view input, bool form) -> string {
        constexpr char digits[] = "0123456789ABCDEF";
        string out;
        for (unsigned char c: input) {
            if (alnum(c) || c == '-' || c == '.' || c == '_' || c == (form ? '*' : '~')) {
                out.push_back(c);
            } else if (form && c == ' ') {
                out.push_back('+');
            } else {
                out.push_back('%');
                out.push_back(digits[c >> 4]);
                out.push_back(digits[c & 15]);
            }
        }
        return out;
    }

    rain_fn url_decode(string_view input, std::error_code &error, bool form) -> string {
        error.clear();
        string out;
        for (std::size_t i = 0; i < input.size(); ++i) {
            auto c = input[i];
            if (c == '%') {
                if (input.size() - i < 3 || hex(input[i + 1]) < 0 || hex(input[i + 2]) < 0) {
                    error = std::make_error_code(std::errc::invalid_argument);
                    return {};
                }
                c = static_cast<char>(hex(input[i + 1]) * 16 + hex(input[i + 2]));
                i += 2;
            } else if (c == '+' && form) {
                c = ' ';
            }
            out.push_back(c);
        }
        return out;
    }

    rain_fn parse_query(string_view query, std::error_code &error, bool form) -> header_fields {
        error.clear();
        header_fields fields;
        while (!query.empty()) {
            auto pair = take(query, '&');
            if (pair.empty()) {
                continue;
            }
            auto name = url_decode(take(pair, '='), error, form);
            if (error) {
                return {};
            }
            auto value = url_decode(pair, error, form);
            if (error) {
                return {};
            }
            fields.push_back({utility::move(name), utility::move(value)});
        }
        return fields;
    }

    rain_fn encode_form(const header_fields &fields) -> string {
        string out;
        for (const auto &f: fields) {
            if (!out.empty()) {
                out.push_back('&');
            }
            out += url_encode(f.name, true) + "=" + url_encode(f.value, true);
        }
        return out;
    }

    rain_fn encode_multipart(const form_parts &parts, string_view boundary) -> string {
        require_field(boundary_ok(boundary));
        string out;
        auto marker = "--" + string(boundary);
        for (auto &p: parts) {
            require_field(clean(p.content_type) && string_view(p.data).find("\r\n" + marker) == npos);
            out += marker + "\r\nContent-Disposition: form-data; name=" + quote(p.name);
            if (p.filename) {
                out += "; filename=" + quote(*p.filename);
            }
            if (!p.content_type.empty()) {
                out += "\r\nContent-Type: " + p.content_type;
            }
            out += "\r\n\r\n";
            out += p.data;
            out += "\r\n";
        }
        return out + marker + "--\r\n";
    }

    rain_fn parse_multipart(string_view body, string_view type, std::error_code &error, std::size_t max_parts) -> form_parts {
        error = std::make_error_code(std::errc::invalid_argument);
        header_fields attrs;
        if (!attributes(type, "multipart/form-data", attrs)) {
            return {};
        }
        string_view boundary;
        for (auto &a: attrs) {
            if (ascii_iequals(a.name, "boundary")) {
                boundary = string_view(a.value);
            }
        }
        if (!boundary_ok(boundary)) {
            return {};
        }
        auto marker = "--" + string(boundary);
        auto sep = "\r\n" + marker;
        if (!body.starts_with(marker)) {
            return {};
        }
        body.remove_prefix(marker.size());
        form_parts out;
        for (;;) {
            if (body == "--" || body.starts_with("--\r\n")) {
                error.clear();
                return out;
            }
            if (!body.starts_with("\r\n")) {
                return {};
            }
            if (out.size() >= max_parts) {
                error = std::make_error_code(std::errc::message_size);
                return {};
            }
            body.remove_prefix(2);
            auto end = body.find("\r\n\r\n");
            form_part part;
            if (end == npos || end > 16384 || !part_headers(body.substr(0, end), part)) {
                return {};
            }
            body.remove_prefix(end + 4);
            std::size_t pos = 0;
            for (;;) {
                pos = body.find(sep, pos);
                if (pos == npos) {
                    return {};
                }
                auto tail = body.substr(pos + sep.size());
                if (tail.starts_with("\r\n") || tail == "--" || tail.starts_with("--\r\n")) {
                    break;
                }
                ++pos;
            }
            part.data = string(body.substr(0, pos));
            out.emplace_back(utility::move(part));
            body.remove_prefix(pos + sep.size());
        }
    }

    rain_fn request::query_params(string_view name) const -> parameter_values {
        std::error_code ec;
        parameter_values values;
        for (auto &f: parse_query(target_.query(), ec)) {
            if (string_view(f.name) == name) {
                values.emplace_back(utility::move(f.value));
            }
        }
        return values;
    }

    rain_fn request::query_param(string_view name) const -> core::container::optional<string> {
        return first(query_params(name));
    }

    rain_fn request::has_query_param(string_view name) const -> bool {
        return !query_params(name).empty();
    }

    rain_fn request::cookie(string_view name) const -> core::container::optional<string> {
        for (auto &h: headers_) {
            if (!ascii_iequals(h.name, "Cookie")) {
                continue;
            }
            string_view cookies(h.value);
            while (!cookies.empty()) {
                auto pair = trim(take(cookies, ';'));
                if (pair.find('=') == npos || trim(take(pair, '=')) != name) {
                    continue;
                }
                pair = trim(pair);
                if (pair.size() >= 2 && pair.front() == '"' && pair.back() == '"') {
                    pair = pair.substr(1, pair.size() - 2);
                }
                return string(pair);
            }
        }
        return {};
    }

    rain_fn request::cookie(string_view name, string_view value) -> request & {
        auto pair = cookie_pair(name, value);
        for (auto &h: headers_) {
            if (ascii_iequals(h.name, "Cookie")) {
                if (!h.value.empty()) {
                    h.value += "; ";
                }
                h.value += pair;
                return *this;
            }
        }
        headers_.push_back({"Cookie", utility::move(pair)});
        return *this;
    }

    rain_fn response::set_cookie(string_view name, string_view value, string_view attributes) -> response & {
        auto pair = cookie_pair(name, value);
        require_field(clean(attributes));
        if (!attributes.empty()) {
            pair += "; " + string(attributes);
        }
        return header("Set-Cookie", pair);
    }

    rain_fn request::form(const header_fields &fields) -> request & {
        body(encode_form(fields));
        replace_type(headers_, "application/x-www-form-urlencoded");
        return *this;
    }

    rain_fn request::multipart(const form_parts &parts, string_view boundary) -> request & {
        auto type = "multipart/form-data; boundary=" + quote(boundary);
        body(encode_multipart(parts, boundary));
        replace_type(headers_, utility::move(type));
        return *this;
    }

    rain_fn request::parts(std::error_code &error) const -> form_parts {
        auto &data = body();
        if ((error = body_error())) {
            return {};
        }
        return parse_multipart(data, header("Content-Type"), error);
    }

    rain_fn request::form_params(string_view name) const -> parameter_values {
        auto type = header("Content-Type");
        parameter_values values;
        std::error_code ec;
        auto kind = trim(take(type, ';'));
        if (ascii_iequals(kind, "application/x-www-form-urlencoded")) {
            auto &data = body();
            if (body_error()) {
                return {};
            }
            for (auto &f: parse_query(data, ec, true)) {
                if (string_view(f.name) == name) {
                    values.emplace_back(utility::move(f.value));
                }
            }
        } else if (ascii_iequals(kind, "multipart/form-data")) {
            for (auto &p: parts(ec)) {
                if (!p.filename && string_view(p.name) == name) {
                    values.emplace_back(utility::move(p.data));
                }
            }
        }
        return values;
    }

    rain_fn request::form_param(string_view name) const -> core::container::optional<string> {
        return first(form_params(name));
    }

    rain_fn request::file(string_view name) const -> core::container::optional<form_part> {
        std::error_code ec;
        for (auto &p: parts(ec)) {
            if (p.filename && string_view(p.name) == name) {
                return utility::move(p);
            }
        }
        return {};
    }
}
