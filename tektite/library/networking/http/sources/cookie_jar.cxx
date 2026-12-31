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
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/networking/http/cookie_jar.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::implements {
    using core::text::string;
    using core::text::string_view;
    constexpr auto cookie_npos = string_view::npos;
    constexpr std::size_t default_max_entries = 256;
    constexpr std::size_t default_max_cookie_bytes = 4096;
    constexpr std::size_t absolute_max_entries = 4096;
    constexpr std::size_t absolute_max_cookie_bytes = 16384;
    constexpr std::size_t max_cookie_path_bytes = 1024;
    constexpr std::size_t max_cookie_domain_bytes = 255;

    enum class cookie_same_site {
        unspecified,
        strict,
        lax,
        none
    };

    struct cookie_entry {
        string name;
        string value;
        string domain;
        string path;
        bool host_only{true};
        bool secure{false};
        bool http_only{false};
        cookie_same_site same_site{cookie_same_site::unspecified};
        bool has_expiry{false};
        std::chrono::system_clock::time_point expires{};
    };

    struct parsed_cookie {
        string name;
        string value;
        string domain;
        string path;
        bool host_only{true};
        bool secure{false};
        bool http_only{false};
        cookie_same_site same_site{cookie_same_site::unspecified};
        bool has_expires{false};
        std::chrono::system_clock::time_point expires{};
        bool has_max_age{false};
        std::int64_t max_age{0};
    };

    rain_fn clamp_limit(const std::size_t value, const std::size_t ceiling) noexcept -> std::size_t {
        if (value == 0) {
            return 1;
        }
        return value > ceiling ? ceiling : value;
    }

    rain_fn is_ows(const char value) noexcept -> bool {
        return value == ' ' || value == '\t';
    }

    rain_fn trim(const string_view text) noexcept -> string_view {
        auto result = text;
        while (!result.empty() && is_ows(result.front())) {
            result.remove_prefix(1);
        }
        while (!result.empty() && is_ows(result.back())) {
            result.remove_suffix(1);
        }
        return result;
    }

    rain_fn ascii_lower(const char value) noexcept -> char {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
    }

    rain_fn lowercase(const string_view text) -> string {
        string result;
        result.reserve(text.size());
        for (const char value: text) {
            result.push_back(ascii_lower(value));
        }
        return result;
    }

    rain_fn valid_name(const string_view name) noexcept -> bool {
        if (name.empty()) {
            return false;
        }
        constexpr string_view extra = "!#$%&'*+-.^_`|~";
        for (const char value: name) {
            const auto octet = static_cast<unsigned char>(value);
            const bool alphanumeric =
                (octet >= '0' && octet <= '9') || (octet >= 'a' && octet <= 'z') || (octet >= 'A' && octet <= 'Z');
            if (!alphanumeric && extra.find(value) == cookie_npos) {
                return false;
            }
        }
        return true;
    }

    rain_fn valid_cookie_value(string_view &value) noexcept -> bool {
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value.remove_prefix(1);
            value.remove_suffix(1);
        }
        for (const unsigned char octet: value) {
            if (octet == 0x21 || (octet >= 0x23 && octet <= 0x2B) || (octet >= 0x2D && octet <= 0x3A) ||
                (octet >= 0x3C && octet <= 0x5B) || (octet >= 0x5D && octet <= 0x7E)) {
                continue;
            }
            return false;
        }
        return true;
    }

    rain_fn valid_domain_text(const string_view text) noexcept -> bool {
        if (text.empty() || text.front() == '.' || text.back() == '.') {
            return false;
        }
        bool previous_dot = false;
        for (const unsigned char octet: text) {
            if (octet == '.') {
                if (previous_dot) {
                    return false;
                }
                previous_dot = true;
                continue;
            }
            previous_dot = false;
            const bool alphanumeric =
                (octet >= '0' && octet <= '9') || (octet >= 'a' && octet <= 'z') || (octet >= 'A' && octet <= 'Z');
            if (!alphanumeric && octet != '-' && octet != '_') {
                return false;
            }
        }
        return true;
    }

    rain_fn valid_path_text(const string_view text) noexcept -> bool {
        for (const unsigned char octet: text) {
            if (octet <= 0x20 || octet >= 0x7F) {
                return false;
            }
        }
        return true;
    }

    rain_fn canonical_host(const string_view input) -> string {
        auto host = trim(input);
        if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
            host.remove_prefix(1);
            host.remove_suffix(1);
        }
        if (host.empty() || host.size() > max_cookie_domain_bytes) {
            return {};
        }
        for (const unsigned char octet: host) {
            const bool alphanumeric =
                (octet >= '0' && octet <= '9') || (octet >= 'a' && octet <= 'z') || (octet >= 'A' && octet <= 'Z');
            if (!alphanumeric && octet != '-' && octet != '_' && octet != '.' && octet != ':' && octet != '%') {
                return {};
            }
        }
        return lowercase(host);
    }

    rain_fn is_ip_literal(const string_view host) noexcept -> bool {
        if (host.find(':') != cookie_npos) {
            return true;
        }
        if (host.empty()) {
            return false;
        }
        for (const char value: host) {
            if (!((value >= '0' && value <= '9') || value == '.')) {
                return false;
            }
        }
        return true;
    }

    rain_fn default_path(const string_view path) noexcept -> string_view {
        if (path.empty() || path.front() != '/') {
            return "/";
        }
        const auto slash = path.rfind('/');
        if (slash == cookie_npos || slash == 0) {
            return "/";
        }
        return path.substr(0, slash);
    }

    rain_fn path_match(const string_view cookie_path, const string_view request_path) noexcept -> bool {
        if (cookie_path.empty()) {
            return false;
        }
        if (cookie_path == request_path) {
            return true;
        }
        if (request_path.size() <= cookie_path.size() || request_path.substr(0, cookie_path.size()) != cookie_path) {
            return false;
        }
        if (cookie_path.back() == '/') {
            return true;
        }
        return request_path[cookie_path.size()] == '/';
    }

    rain_fn parse_same_site(const string_view value) noexcept -> cookie_same_site {
        if (ascii_iequals(value, "strict")) {
            return cookie_same_site::strict;
        }
        if (ascii_iequals(value, "lax")) {
            return cookie_same_site::lax;
        }
        if (ascii_iequals(value, "none")) {
            return cookie_same_site::none;
        }
        return cookie_same_site::unspecified;
    }

    rain_fn parse_digits(const string_view text, std::uint64_t &value) noexcept -> bool {
        if (text.empty() || text.size() > 18) {
            return false;
        }
        value = 0;
        for (const char digit: text) {
            if (digit < '0' || digit > '9') {
                return false;
            }
            value = value * 10 + static_cast<unsigned>(digit - '0');
        }
        return true;
    }

    rain_fn parse_max_age(const string_view text, std::int64_t &result) noexcept -> bool {
        if (text.empty()) {
            return false;
        }
        auto digits = text;
        bool negative = false;
        if (digits.front() == '-') {
            negative = true;
            digits.remove_prefix(1);
        }
        if (digits.empty()) {
            return false;
        }
        constexpr std::uint64_t limit = 100000000000ULL;
        std::uint64_t value = 0;
        for (const char digit: digits) {
            if (digit < '0' || digit > '9') {
                return false;
            }
            if (value < limit) {
                value = value * 10 + static_cast<unsigned>(digit - '0');
                if (value > limit) {
                    value = limit;
                }
            }
        }
        result = negative ? -static_cast<std::int64_t>(value) : static_cast<std::int64_t>(value);
        return true;
    }

    rain_fn is_date_delimiter(const char value) noexcept -> bool {
        const auto octet = static_cast<unsigned char>(value);
        return octet == 0x09 || (octet >= 0x20 && octet <= 0x2F) || (octet >= 0x3B && octet <= 0x40) ||
               (octet >= 0x5B && octet <= 0x60) || (octet >= 0x7B && octet <= 0x7E);
    }

    rain_fn parse_time_of_day(const string_view text, int &hour, int &minute, int &second) noexcept -> bool {
        const auto first = text.find(':');
        if (first == cookie_npos) {
            return false;
        }
        const auto rest = text.substr(first + 1);
        const auto second_colon = rest.find(':');
        if (second_colon == cookie_npos) {
            return false;
        }
        const auto tail = rest.substr(second_colon + 1);
        if (tail.find(':') != cookie_npos) {
            return false;
        }
        std::uint64_t parsed_hour = 0;
        std::uint64_t parsed_minute = 0;
        std::uint64_t parsed_second = 0;
        if (!parse_digits(text.substr(0, first), parsed_hour) || !parse_digits(rest.substr(0, second_colon), parsed_minute) ||
            !parse_digits(tail, parsed_second)) {
            return false;
        }
        if (parsed_hour > 23 || parsed_minute > 59 || parsed_second > 59) {
            return false;
        }
        hour = static_cast<int>(parsed_hour);
        minute = static_cast<int>(parsed_minute);
        second = static_cast<int>(parsed_second);
        return true;
    }

    rain_fn month_number(const string_view token) noexcept -> int {
        static constexpr string_view names[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
        if (token.size() < 3) {
            return 0;
        }
        const auto prefix = token.substr(0, 3);
        for (std::size_t index = 0; index < 12; ++index) {
            if (ascii_iequals(prefix, names[index])) {
                return static_cast<int>(index + 1);
            }
        }
        return 0;
    }

    rain_fn days_from_civil(const int year_value, const unsigned month, const unsigned day) noexcept -> std::int64_t {
        int year = year_value;
        year -= month <= 2 ? 1 : 0;
        const std::int64_t era = (year >= 0 ? year : year - 399) / 400;
        const unsigned year_of_era = static_cast<unsigned>(year - era * 400);
        const unsigned shifted_month = month > 2 ? month - 3 : month + 9;
        const unsigned day_of_year = (153 * shifted_month + 2) / 5 + day - 1;
        const unsigned day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
        return era * 146097 + static_cast<std::int64_t>(day_of_era) - 719468;
    }

    rain_fn days_in_month(const int year, const int month) noexcept -> int {
        static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) {
            return 29;
        }
        return days[month - 1];
    }

    rain_fn parse_cookie_date(const string_view text, std::chrono::system_clock::time_point &result) -> bool {
        core::collections::vector<string_view> tokens;
        std::size_t position = 0;
        while (position < text.size()) {
            while (position < text.size() && is_date_delimiter(text[position])) {
                ++position;
            }
            const auto start = position;
            while (position < text.size() && !is_date_delimiter(text[position])) {
                ++position;
            }
            if (position > start) {
                tokens.push_back(text.substr(start, position - start));
            }
        }
        int hour = -1;
        int minute = -1;
        int second = -1;
        int day = -1;
        int month = -1;
        int year = -1;
        for (const auto token: tokens) {
            if (hour < 0 && token.find(':') != cookie_npos) {
                int parsed_hour = 0;
                int parsed_minute = 0;
                int parsed_second = 0;
                if (parse_time_of_day(token, parsed_hour, parsed_minute, parsed_second)) {
                    hour = parsed_hour;
                    minute = parsed_minute;
                    second = parsed_second;
                    continue;
                }
            }
            if (day < 0 && !token.empty() && token.size() <= 2) {
                std::uint64_t value = 0;
                if (parse_digits(token, value) && value >= 1 && value <= 31) {
                    day = static_cast<int>(value);
                    continue;
                }
            }
            if (month < 0) {
                const auto value = month_number(token);
                if (value > 0) {
                    month = value;
                    continue;
                }
            }
            if (year < 0 && token.size() >= 2 && token.size() <= 4) {
                std::uint64_t value = 0;
                if (parse_digits(token, value)) {
                    if (token.size() == 2) {
                        value += value < 70 ? 2000 : 1900;
                    }
                    if (value >= 1601 && value <= 9999) {
                        year = static_cast<int>(value);
                        continue;
                    }
                }
            }
        }
        if (hour < 0 || minute < 0 || second < 0 || day < 0 || month < 0 || year < 0) {
            return false;
        }
        if (day > days_in_month(year, month)) {
            return false;
        }
        const auto days = days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
        const auto seconds = days * 86400 + static_cast<std::int64_t>(hour) * 3600 + static_cast<std::int64_t>(minute) * 60 +
                             static_cast<std::int64_t>(second);
        using clock = std::chrono::system_clock;
        using std::chrono::duration_cast;
        const auto earliest = (clock::time_point::min)();
        const auto latest = (clock::time_point::max)();
        if (seconds < duration_cast<std::chrono::seconds>(earliest.time_since_epoch()).count()) {
            result = earliest;
        } else if (seconds > duration_cast<std::chrono::seconds>(latest.time_since_epoch()).count()) {
            result = latest;
        } else {
            result = clock::time_point{duration_cast<clock::duration>(std::chrono::seconds{seconds})};
        }
        return true;
    }

    rain_fn parse_set_cookie(const string_view raw, const request_target &origin, const std::size_t max_cookie_bytes,
                             parsed_cookie &result) -> bool {
        const std::size_t parse_limit =
            max_cookie_bytes > (static_cast<std::size_t>(-1) - 1024) / 4 ? static_cast<std::size_t>(-1) : max_cookie_bytes * 4 + 1024;
        if (raw.size() > parse_limit) {
            return false;
        }
        const auto host = canonical_host(origin.host());
        if (host.empty()) {
            return false;
        }
        const auto semicolon = raw.find(';');
        const auto pair = raw.substr(0, semicolon);
        auto rest = semicolon == cookie_npos ? string_view{} : raw.substr(semicolon + 1);
        const auto equal = pair.find('=');
        if (equal == cookie_npos) {
            return false;
        }
        auto name = trim(pair.substr(0, equal));
        auto value = trim(pair.substr(equal + 1));
        if (!valid_name(name) || !valid_cookie_value(value)) {
            return false;
        }
        if (name.size() > max_cookie_bytes || value.size() > max_cookie_bytes - name.size()) {
            return false;
        }
        result.name = string(name);
        result.value = string(value);
        bool has_domain = false;
        string domain;
        bool has_path = false;
        string path;
        while (!rest.empty()) {
            const auto next = rest.find(';');
            const auto item = trim(rest.substr(0, next));
            rest = next == cookie_npos ? string_view{} : rest.substr(next + 1);
            if (item.empty()) {
                continue;
            }
            const auto separator = item.find('=');
            const auto attribute = trim(item.substr(0, separator));
            auto attribute_value = separator == cookie_npos ? string_view{} : trim(item.substr(separator + 1));
            if (attribute_value.size() >= 2 && attribute_value.front() == '"' && attribute_value.back() == '"') {
                attribute_value.remove_prefix(1);
                attribute_value.remove_suffix(1);
            }
            if (ascii_iequals(attribute, "expires")) {
                std::chrono::system_clock::time_point expires{};
                if (parse_cookie_date(attribute_value, expires)) {
                    result.has_expires = true;
                    result.expires = expires;
                }
            } else if (ascii_iequals(attribute, "max-age")) {
                std::int64_t max_age = 0;
                if (parse_max_age(attribute_value, max_age)) {
                    result.has_max_age = true;
                    result.max_age = max_age;
                }
            } else if (ascii_iequals(attribute, "domain")) {
                if (attribute_value.empty()) {
                    continue;
                }
                if (attribute_value.front() == '.') {
                    attribute_value.remove_prefix(1);
                }
                if (attribute_value.size() > max_cookie_domain_bytes || !valid_domain_text(attribute_value)) {
                    return false;
                }
                has_domain = true;
                domain = lowercase(attribute_value);
            } else if (ascii_iequals(attribute, "path")) {
                if (!attribute_value.empty() && attribute_value.front() == '/' && attribute_value.size() <= max_cookie_path_bytes &&
                    valid_path_text(attribute_value)) {
                    has_path = true;
                    path = string(attribute_value);
                }
            } else if (ascii_iequals(attribute, "secure")) {
                result.secure = true;
            } else if (ascii_iequals(attribute, "httponly")) {
                result.http_only = true;
            } else if (ascii_iequals(attribute, "samesite")) {
                result.same_site = parse_same_site(attribute_value);
            }
        }
        if (has_domain) {
            if (is_ip_literal(host) || domain != host) {
                return false;
            }
            result.host_only = false;
            result.domain = utility::move(domain);
        } else {
            result.host_only = true;
            result.domain = host;
        }
        if (!has_path) {
            const auto fallback = default_path(origin.path());
            if (fallback.size() > max_cookie_path_bytes) {
                return false;
            }
            path = string(fallback);
        }
        result.path = utility::move(path);
        return true;
    }

    rain_fn purge_expired(core::collections::vector<cookie_entry> &entries, const std::chrono::system_clock::time_point now) -> void {
        for (std::size_t index = 0; index < entries.size();) {
            if (entries[index].has_expiry && entries[index].expires <= now) {
                entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
            } else {
                ++index;
            }
        }
    }
}

namespace rainy::networking::http {
    struct cookie_jar::state {
        mutable foundation::concurrency::mutex mutex;
        core::collections::vector<implements::cookie_entry> entries;
        std::size_t max_entries{implements::default_max_entries};
        std::size_t max_cookie_bytes{implements::default_max_cookie_bytes};
    };

    cookie_jar::cookie_jar() : state_(core::memory::make_shared<state>()) {
    }

    cookie_jar::cookie_jar(const std::size_t max_entries, const std::size_t max_cookie_bytes) :
        state_(core::memory::make_shared<state>()) {
        state_->max_entries = implements::clamp_limit(max_entries, implements::absolute_max_entries);
        state_->max_cookie_bytes = implements::clamp_limit(max_cookie_bytes, implements::absolute_max_cookie_bytes);
    }

    cookie_jar::~cookie_jar() = default;

    cookie_jar::cookie_jar(cookie_jar &&right) noexcept = default;

    rain_fn cookie_jar::operator=(cookie_jar &&right) noexcept -> cookie_jar & = default;

    rain_fn cookie_jar::store(const request_target &origin, const core::text::string_view set_cookie) -> bool {
        if (!state_) {
            return false;
        }
        implements::parsed_cookie parsed;
        if (!implements::parse_set_cookie(set_cookie, origin, state_->max_cookie_bytes, parsed)) {
            return false;
        }
        const auto now = std::chrono::system_clock::now();
        bool has_expiry = false;
        bool expired = false;
        std::chrono::system_clock::time_point expires{};
        if (parsed.has_max_age) {
            if (parsed.max_age <= 0) {
                expired = true;
            } else {
                has_expiry = true;
                constexpr std::int64_t max_age_cap = 100LL * 365 * 24 * 60 * 60;
                expires = parsed.max_age > max_age_cap ? (std::chrono::system_clock::time_point::max)()
                                                       : now + std::chrono::seconds{parsed.max_age};
            }
        } else if (parsed.has_expires) {
            has_expiry = true;
            expires = parsed.expires;
            expired = expires <= now;
        }

        foundation::concurrency::lock_guard<foundation::concurrency::mutex> guard(state_->mutex);
        auto &entries = state_->entries;
        implements::purge_expired(entries, now);
        auto existing = entries.begin();
        while (existing != entries.end() &&
               (existing->name != parsed.name || existing->domain != parsed.domain || existing->path != parsed.path)) {
            ++existing;
        }
        if (expired) {
            if (existing != entries.end()) {
                entries.erase(existing);
            }
            return true;
        }

        implements::cookie_entry entry;
        entry.name = utility::move(parsed.name);
        entry.value = utility::move(parsed.value);
        entry.domain = utility::move(parsed.domain);
        entry.path = utility::move(parsed.path);
        entry.host_only = parsed.host_only;
        entry.secure = parsed.secure;
        entry.http_only = parsed.http_only;
        entry.same_site = parsed.same_site;
        entry.has_expiry = has_expiry;
        entry.expires = expires;

        if (existing != entries.end()) {
            *existing = utility::move(entry);
        } else {
            if (entries.size() >= state_->max_entries) {
                entries.erase(entries.begin());
            }
            entries.push_back(utility::move(entry));
        }
        return true;
    }

    rain_fn cookie_jar::header(const request_target &destination) const -> core::text::string {
        core::text::string result;
        if (!state_) {
            return result;
        }
        const auto host = implements::canonical_host(destination.host());
        if (host.empty()) {
            return result;
        }
        const auto scheme = implements::lowercase(destination.scheme());
        const bool secure_transport = scheme == "https";
        core::text::string_view request_path(destination.path());
        if (request_path.empty() || request_path.front() != '/') {
            request_path = core::text::string_view{"/"};
        }
        const auto now = std::chrono::system_clock::now();
        foundation::concurrency::lock_guard<foundation::concurrency::mutex> guard(state_->mutex);
        implements::purge_expired(state_->entries, now);
        core::collections::vector<const implements::cookie_entry *> selected;
        for (const auto &entry: state_->entries) {
            if (entry.domain != host) {
                continue;
            }
            if (entry.secure && !secure_transport) {
                continue;
            }
            if (!implements::path_match(core::text::string_view(entry.path), request_path)) {
                continue;
            }
            std::size_t position = 0;
            while (position < selected.size() && selected[position]->path.size() >= entry.path.size()) {
                ++position;
            }
            selected.insert(selected.begin() + static_cast<std::ptrdiff_t>(position), &entry);
        }
        for (const auto *entry: selected) {
            if (!result.empty()) {
                result += "; ";
            }
            result += entry->name;
            result.push_back('=');
            result += entry->value;
        }
        return result;
    }

    rain_fn cookie_jar::clear() -> void {
        if (!state_) {
            return;
        }
        foundation::concurrency::lock_guard<foundation::concurrency::mutex> guard(state_->mutex);
        state_->entries.clear();
    }

    rain_fn cookie_jar::size() const -> std::size_t {
        if (!state_) {
            return 0;
        }
        const auto now = std::chrono::system_clock::now();
        foundation::concurrency::lock_guard<foundation::concurrency::mutex> guard(state_->mutex);
        implements::purge_expired(state_->entries, now);
        return state_->entries.size();
    }
}
