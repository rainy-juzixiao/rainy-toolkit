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
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/response.hpp>

namespace rainy::networking::http::implements {
    using core::text::string;
    using core::text::string_view;
    constexpr auto npos = string_view::npos;

    static rain_fn alnum(char c) -> bool {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static rain_fn hex(char c) -> int {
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

    static rain_fn trim(string_view s) -> string_view {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
            s = s.substr(1);
        }
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
            s = s.substr(0, s.size() - 1);
        }
        return s;
    }

    static rain_fn take(string_view &s, char delimiter) -> string_view {
        auto pos = s.find(delimiter);
        auto part = s.substr(0, pos);
        s = pos == npos ? string_view{} : s.substr(pos + 1);
        return part;
    }

    static rain_fn clean(string_view s) -> bool {
        for (unsigned char c: s) {
            if (c < 32 || c == 127) {
                return false;
            }
        }
        return true;
    }

    static rain_fn token(string_view s) -> bool {
        for (char c: s) {
            if (!alnum(c) && string_view{"!#$%&'*+-.^_`|~"}.find(c) == npos) {
                return false;
            }
        }
        return !s.empty();
    }

    static rain_fn require_field(bool ok) -> void {
        if (!ok) {
            throw core::exceptions::logic::logic_error("invalid HTTP field");
        }
    }

    static rain_fn cookie_pair(string_view name, string_view value) -> string {
        require_field(token(name));
        for (unsigned char c: value) {
            require_field(c > 32 && c < 127 && c != '"' && c != ',' && c != ';' && c != '\\');
        }
        return string(name) + "=" + string(value);
    }

    static rain_fn boundary_ok(string_view s) -> bool {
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
    static rain_fn attributes(string_view text, string_view kind, header_fields &fields) -> bool {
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
                text = text.substr(1);
                while (!text.empty() && text.front() != '"') {
                    if (text.front() == '\\') {
                        text = text.substr(1);
                    }
                    if (text.empty()) {
                        return false;
                    }
                    value.push_back(text.front());
                    text = text.substr(1);
                }
                if (text.empty()) {
                    return false;
                }
                text = trim(text.substr(1));
                if (!text.empty()) {
                    if (text.front() != ';') {
                        return false;
                    }
                    text = text.substr(1);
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

    rain_fn parse_media_type(string_view value, string_view &type, string_view &subtype, header_fields &parameters) -> bool {
        value = trim(value);
        const auto media = trim(value.substr(0, value.find(';')));
        const auto slash = media.find('/');
        if (slash == npos || value.back() == ';') {
            return false;
        }
        type = media.substr(0, slash);
        subtype = media.substr(slash + 1);
        return token(type) && token(subtype) && attributes(value, media, parameters);
    }

    static rain_fn quote(string_view text) -> string {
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

    static rain_fn parse_part_headers(string_view raw, multipart_part_info &info) -> bool {
        bool disposition = false, named = false;
        info.name.clear();
        info.filename.reset();
        info.content_type.clear();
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
                        info.name = utility::move(a.value);
                        named = true;
                    }
                    if (ascii_iequals(a.name, "filename")) {
                        info.filename.emplace(utility::move(a.value));
                    }
                }
            } else if (ascii_iequals(name, "Content-Type")) {
                if (!info.content_type.empty() || trim(line).empty()) {
                    return false;
                }
                info.content_type = string(trim(line));
            }
        }
        return named;
    }

    static rain_fn part_headers(string_view raw, form_part &part) -> bool {
        multipart_part_info info;
        if (!parse_part_headers(raw, info)) {
            return false;
        }
        part.name = utility::move(info.name);
        if (info.filename) {
            part.filename.emplace(utility::move(*info.filename));
        }
        part.content_type = utility::move(info.content_type);
        return true;
    }

    static rain_fn replace_type(header_fields &fields, string value) -> void {
        header_fields updated;
        for (auto &f: fields) {
            if (!ascii_iequals(f.name, "Content-Type")) {
                updated.emplace_back(f);
            }
        }
        updated.push_back({"Content-Type", utility::move(value)});
        fields = utility::move(updated);
    }

    static rain_fn first(parameter_values values) -> core::container::optional<string> {
        if (values.empty()) {
            return {};
        }
        return utility::move(values.front());
    }

    class multipart_reader {
    public:
        multipart_reader(multipart_begin_handler &begin, body_sink &sink, multipart_end_handler &end, const multipart_limits &limits,
                         string_view boundary) : begin_(begin), sink_(sink), end_(end), limits_(limits) {
            marker_.append("--");
            marker_.append(boundary.data(), boundary.size());
            separator_.append("\r\n");
            separator_.append(marker_.data(), marker_.size());
        }

        rain_fn feed(string_view bytes) -> std::error_code {
            if (error_) {
                return error_;
            }
            auto remaining = bytes;
            while (!remaining.empty() && !completed_) {
                std::error_code error;
                switch (phase_) {
                    case phase::initial:
                        error = feed_initial(remaining);
                        break;
                    case phase::headers:
                        error = feed_headers(remaining);
                        break;
                    case phase::data:
                        error = feed_data(remaining);
                        break;
                    case phase::epilogue:
                        remaining = {};
                        break;
                }
                if (error) {
                    error_ = error;
                    return error_;
                }
            }
            return {};
        }

        rain_fn finish() -> std::error_code {
            if (error_) {
                return error_;
            }
            if (completed_) {
                return {};
            }
            if (phase_ == phase::initial && initial_stage_ == 4) {
                completed_ = true;
                return {};
            }
            if (phase_ == phase::data && data_matched_ == separator_.size() && look_stage_ == 3) {
                auto error = finish_part();
                if (error) {
                    error_ = error;
                    return error_;
                }
                completed_ = true;
                return {};
            }
            error_ = std::make_error_code(std::errc::invalid_argument);
            return error_;
        }

    private:
        enum class phase {
            initial,
            headers,
            data,
            epilogue
        };

        rain_fn start_part() -> std::error_code {
            if (parts_started_ >= limits_.max_parts) {
                return std::make_error_code(std::errc::message_size);
            }
            ++parts_started_;
            header_buffer_.clear();
            data_matched_ = 0;
            look_stage_ = 0;
            part_size_ = 0;
            phase_ = phase::headers;
            return {};
        }

        rain_fn finish_part() -> std::error_code {
            if (!end_) {
                return {};
            }
            try {
                return end_();
            } catch (...) {
                return std::make_error_code(std::errc::io_error);
            }
        }

        rain_fn emit(string_view bytes) -> std::error_code {
            if (bytes.empty()) {
                return {};
            }
            if (part_size_ > limits_.max_part_size || bytes.size() > limits_.max_part_size - part_size_) {
                return std::make_error_code(std::errc::message_size);
            }
            part_size_ += bytes.size();
            if (!sink_) {
                return {};
            }
            try {
                return sink_(bytes);
            } catch (...) {
                return std::make_error_code(std::errc::io_error);
            }
        }

        rain_fn begin_part(string_view raw) -> std::error_code {
            multipart_part_info info;
            if (!parse_part_headers(raw, info)) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            if (!begin_) {
                return {};
            }
            try {
                return begin_(info);
            } catch (...) {
                return std::make_error_code(std::errc::io_error);
            }
        }

        rain_fn feed_initial(string_view &remaining) -> std::error_code {
            while (!remaining.empty()) {
                const char c = remaining.front();
                if (initial_stage_ == 0) {
                    if (c != marker_[initial_matched_]) {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                    remaining = remaining.substr(1);
                    ++initial_matched_;
                    if (initial_matched_ == marker_.size()) {
                        initial_stage_ = 1;
                    }
                    continue;
                }
                if (initial_stage_ == 1) {
                    remaining = remaining.substr(1);
                    if (c == '\r') {
                        initial_stage_ = 2;
                    } else if (c == '-') {
                        initial_stage_ = 3;
                    } else {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                } else if (initial_stage_ == 2) {
                    if (c != '\n') {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                    remaining = remaining.substr(1);
                    return start_part();
                } else if (initial_stage_ == 3) {
                    if (c != '-') {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                    remaining = remaining.substr(1);
                    initial_stage_ = 4;
                } else if (initial_stage_ == 4) {
                    if (c != '\r') {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                    remaining = remaining.substr(1);
                    initial_stage_ = 5;
                } else {
                    if (c != '\n') {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                    remaining = remaining.substr(1);
                    remaining = {};
                    completed_ = true;
                    phase_ = phase::epilogue;
                }
            }
            return {};
        }

        rain_fn feed_headers(string_view &remaining) -> std::error_code {
            while (!remaining.empty()) {
                header_buffer_.push_back(remaining.front());
                remaining = remaining.substr(1);
                const auto size = header_buffer_.size();
                if (size >= 4 && header_buffer_[size - 4] == '\r' && header_buffer_[size - 3] == '\n' &&
                    header_buffer_[size - 2] == '\r' && header_buffer_[size - 1] == '\n') {
                    const auto length = size - 4;
                    if (length > limits_.max_header_size) {
                        return std::make_error_code(std::errc::message_size);
                    }
                    auto error = begin_part(string_view(header_buffer_.data(), length));
                    if (error) {
                        return error;
                    }
                    header_buffer_.clear();
                    phase_ = phase::data;
                    data_matched_ = 0;
                    look_stage_ = 0;
                    part_size_ = 0;
                    return {};
                }
                if (size > limits_.max_header_size && size - limits_.max_header_size >= 4) {
                    return std::make_error_code(std::errc::message_size);
                }
            }
            return {};
        }

        rain_fn reject_candidate() -> std::error_code {
            auto error = emit(separator_);
            if (error) {
                return error;
            }
            switch (look_stage_) {
                case 1:
                    error = emit("\r");
                    break;
                case 2:
                    error = emit("-");
                    break;
                case 3:
                    error = emit("--");
                    break;
                case 4:
                    error = emit("--\r");
                    break;
                default:
                    break;
            }
            if (error) {
                return error;
            }
            look_stage_ = 0;
            data_matched_ = 0;
            return {};
        }

        rain_fn feed_data(string_view &remaining) -> std::error_code {
            const string_view separator(separator_);
            while (!remaining.empty()) {
                if (data_matched_ == separator.size()) {
                    const char c = remaining.front();
                    if (look_stage_ == 0) {
                        if (c == '\r') {
                            remaining = remaining.substr(1);
                            look_stage_ = 1;
                            continue;
                        }
                        if (c == '-') {
                            remaining = remaining.substr(1);
                            look_stage_ = 2;
                            continue;
                        }
                    } else if (look_stage_ == 1) {
                        if (c == '\n') {
                            remaining = remaining.substr(1);
                            auto error = finish_part();
                            if (error) {
                                return error;
                            }
                            return start_part();
                        }
                    } else if (look_stage_ == 2) {
                        if (c == '-') {
                            remaining = remaining.substr(1);
                            look_stage_ = 3;
                            continue;
                        }
                    } else if (look_stage_ == 3) {
                        if (c == '\r') {
                            remaining = remaining.substr(1);
                            look_stage_ = 4;
                            continue;
                        }
                    } else if (c == '\n') {
                        remaining = remaining.substr(1);
                        auto error = finish_part();
                        if (error) {
                            return error;
                        }
                        completed_ = true;
                        phase_ = phase::epilogue;
                        return {};
                    }
                    auto error = reject_candidate();
                    if (error) {
                        return error;
                    }
                    continue;
                }
                if (data_matched_ == 0) {
                    const auto pos = remaining.find('\r');
                    if (pos == string_view::npos) {
                        auto error = emit(remaining);
                        remaining = {};
                        return error;
                    }
                    if (pos != 0) {
                        auto error = emit(remaining.substr(0, pos));
                        if (error) {
                            return error;
                        }
                        remaining = remaining.substr(pos);
                        continue;
                    }
                    remaining = remaining.substr(1);
                    data_matched_ = 1;
                    continue;
                }
                const char c = remaining.front();
                if (c == separator[data_matched_]) {
                    remaining = remaining.substr(1);
                    ++data_matched_;
                } else {
                    auto error = emit(separator.substr(0, data_matched_));
                    if (error) {
                        return error;
                    }
                    data_matched_ = 0;
                }
            }
            return {};
        }

        multipart_begin_handler &begin_;
        body_sink &sink_;
        multipart_end_handler &end_;
        const multipart_limits &limits_;
        string marker_;
        string separator_;
        phase phase_{phase::initial};
        std::error_code error_;
        string header_buffer_;
        std::size_t initial_matched_{0};
        int initial_stage_{0};
        std::size_t data_matched_{0};
        int look_stage_{0};
        std::size_t part_size_{0};
        std::size_t parts_started_{0};
        bool completed_{false};
    };

    class multipart_writer {
    public:
        multipart_writer(multipart_part_sources parts, string_view boundary) : parts_(utility::move(parts)), boundary_(boundary) {
            separator_.append("\r\n--");
            separator_.append(boundary_.data(), boundary_.size());
        }

        multipart_writer(const multipart_writer &) = delete;

        rain_fn operator=(const multipart_writer &)->multipart_writer & = delete;

        multipart_writer(multipart_writer &&) noexcept = default;

        rain_fn produce(string &output, std::size_t maximum) -> std::error_code {
            if (error_) {
                return error_;
            }
            if (maximum == 0) {
                error_ = std::make_error_code(std::errc::invalid_argument);
                return error_;
            }
            if (!validated_) {
                error_ = validate();
                if (error_) {
                    return error_;
                }
                validated_ = true;
            }
            while (output.size() < maximum) {
                if (pending_offset_ < pending_.size()) {
                    const auto room = maximum - output.size();
                    const auto available = pending_.size() - pending_offset_;
                    const auto count = available < room ? available : room;
                    output.append(pending_.data() + pending_offset_, count);
                    pending_offset_ += count;
                    if (pending_offset_ == pending_.size()) {
                        pending_.clear();
                        pending_offset_ = 0;
                    }
                    continue;
                }
                if (phase_ == phase::done) {
                    break;
                }
                std::error_code error;
                switch (phase_) {
                    case phase::initial:
                        error = fill_initial();
                        break;
                    case phase::headers:
                        error = fill_headers();
                        break;
                    case phase::data:
                        error = fill_data();
                        break;
                    case phase::delimiter:
                        error = fill_delimiter();
                        break;
                    default:
                        break;
                }
                if (error) {
                    error_ = error;
                    return error_;
                }
            }
            return {};
        }

    private:
        enum class phase {
            initial,
            headers,
            data,
            delimiter,
            done
        };

        rain_fn validate() -> std::error_code {
            if (!boundary_ok(boundary_)) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            for (const auto &part: parts_) {
                if (!clean(part.info.name) || !clean(part.info.content_type)) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
                if (part.info.filename && !clean(*part.info.filename)) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
            }
            return {};
        }

        rain_fn append_quoted(string_view text) -> void {
            auto quoted = quote(text);
            pending_.append(quoted.data(), quoted.size());
        }

        rain_fn fill_initial() -> std::error_code {
            pending_.clear();
            pending_offset_ = 0;
            pending_.push_back('-');
            pending_.push_back('-');
            pending_.append(boundary_.data(), boundary_.size());
            if (parts_.empty()) {
                pending_.append("--\r\n");
                phase_ = phase::done;
            } else {
                pending_.append("\r\n");
                index_ = 0;
                phase_ = phase::headers;
            }
            return {};
        }

        rain_fn fill_headers() -> std::error_code {
            pending_.clear();
            pending_offset_ = 0;
            const auto &info = parts_[index_].info;
            pending_.append("Content-Disposition: form-data; name=");
            append_quoted(info.name);
            if (info.filename) {
                pending_.append("; filename=");
                append_quoted(*info.filename);
            }
            if (!info.content_type.empty()) {
                pending_.append("\r\nContent-Type: ");
                pending_.append(info.content_type.data(), info.content_type.size());
            }
            pending_.append("\r\n\r\n");
            carry_.clear();
            data_done_ = false;
            phase_ = phase::data;
            return {};
        }

        rain_fn fill_data() -> std::error_code {
            pending_.clear();
            pending_offset_ = 0;
            if (!data_done_) {
                if (!parts_[index_].source) {
                    data_done_ = true;
                } else {
                    auto error = pull_body(parts_[index_].source, scratch_, body_block_size);
                    if (error) {
                        return error;
                    }
                    if (scratch_.empty()) {
                        data_done_ = true;
                    } else {
                        work_.clear();
                        work_.append(carry_.data(), carry_.size());
                        work_.append(scratch_.data(), scratch_.size());
                        if (work_.find(separator_.data(), 0, separator_.size()) != string::npos) {
                            return std::make_error_code(std::errc::invalid_argument);
                        }
                        const auto limit = separator_.size() - 1;
                        auto candidate = work_.size() < limit ? work_.size() : limit;
                        std::size_t keep = 0;
                        while (candidate > 0) {
                            if (string_view(work_.data() + work_.size() - candidate, candidate) ==
                                string_view(separator_.data(), candidate)) {
                                keep = candidate;
                                break;
                            }
                            --candidate;
                        }
                        pending_.append(work_.data(), work_.size() - keep);
                        carry_.clear();
                        if (keep > 0) {
                            carry_.append(work_.data() + work_.size() - keep, keep);
                        }
                        return {};
                    }
                }
            }
            pending_.append(carry_.data(), carry_.size());
            carry_.clear();
            phase_ = phase::delimiter;
            return {};
        }

        rain_fn fill_delimiter() -> std::error_code {
            pending_.clear();
            pending_offset_ = 0;
            pending_.append(separator_.data(), separator_.size());
            if (index_ + 1 < parts_.size()) {
                pending_.append("\r\n");
                ++index_;
                phase_ = phase::headers;
            } else {
                pending_.append("--\r\n");
                phase_ = phase::done;
            }
            return {};
        }

        multipart_part_sources parts_;
        string boundary_;
        string separator_;
        phase phase_{phase::initial};
        std::size_t index_{0};
        string pending_;
        std::size_t pending_offset_{0};
        string carry_;
        string scratch_;
        string work_;
        std::error_code error_;
        bool validated_{false};
        bool data_done_{false};
    };
}

namespace rainy::networking::http {
    using core::text::string;
    using core::text::string_view;
    constexpr auto npos = string_view::npos;
    using implements::alnum;
    using implements::ascii_iequals;
    using implements::attributes;
    using implements::boundary_ok;
    using implements::clean;
    using implements::cookie_pair;
    using implements::first;
    using implements::hex;
    using implements::part_headers;
    using implements::quote;
    using implements::replace_type;
    using implements::require_field;
    using implements::take;
    using implements::trim;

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

    rain_fn read_multipart(const request &incoming, multipart_begin_handler begin, body_sink sink, multipart_end_handler end,
                           multipart_limits limits) -> result {
        header_fields attrs;
        if (!attributes(incoming.header("Content-Type"), "multipart/form-data", attrs)) {
            return result{std::make_error_code(std::errc::invalid_argument)};
        }
        string_view boundary;
        for (auto &a: attrs) {
            if (ascii_iequals(a.name, "boundary")) {
                boundary = string_view(a.value);
            }
        }
        if (!boundary_ok(boundary)) {
            return result{std::make_error_code(std::errc::invalid_argument)};
        }
        implements::multipart_reader reader(begin, sink, end, limits, boundary);
        std::error_code error;
        try {
            body_sink feed = [&](string_view bytes) -> std::error_code { return reader.feed(bytes); };
            error = incoming.read_body(utility::move(feed)).error();
            if (!error) {
                error = reader.finish();
            }
        } catch (...) {
            error = std::make_error_code(std::errc::io_error);
        }
        return error ? result{error} : result{response{}};
    }

    rain_fn make_multipart_source(multipart_part_sources parts, string_view boundary) -> body_source {
        implements::multipart_writer writer(utility::move(parts), boundary);
        return body_source([state = utility::move(writer)](string &output, std::size_t maximum) mutable -> std::error_code {
            return state.produce(output, maximum);
        });
    }
}
