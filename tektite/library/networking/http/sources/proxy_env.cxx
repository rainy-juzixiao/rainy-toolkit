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
#include <rainy/core/system.hpp>
#include <rainy/networking/http/implements/proxy_env.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::implements {
    namespace {
        using core::container::optional;
        using core::text::string;
        using core::text::string_view;

        std::uint16_t default_port(proxy_kind kind) noexcept {
            return kind == proxy_kind::http ? 80 : 1080;
        }

        string_view trim(string_view value) noexcept {
            const auto first = value.find_first_not_of(" \t");
            return first == string_view::npos ? string_view{} : value.substr(first, value.find_last_not_of(" \t") - first + 1);
        }

        int hex(char value) noexcept {
            if (value >= '0' && value <= '9') {
                return value - '0';
            }
            if (value >= 'a' && value <= 'f') {
                return value - 'a' + 10;
            }
            if (value >= 'A' && value <= 'F') {
                return value - 'A' + 10;
            }
            return -1;
        }

        bool decode_credentials(string_view input, string &output) {
            while (!input.empty()) {
                if (input.front() != '%') {
                    output += input.front();
                    input = input.substr(1);
                    continue;
                }
                if (input.size() < 3) {
                    return false;
                }
                const auto high = hex(input[1]);
                const auto low = hex(input[2]);
                if (high < 0 || low < 0) {
                    return false;
                }
                output += static_cast<char>(16 * high + low);
                input = input.substr(3);
            }
            return true;
        }

        optional<proxy_target> parse_proxy_url(string_view value, bool tunnel) {
            value = trim(value);
            const auto separator = value.find("://");
            if (separator == string_view::npos || !is_target_text(value)) {
                return {};
            }
            const auto scheme = value.substr(0, separator);
            proxy_kind kind;
            if (ascii_iequals(scheme, "http")) {
                kind = proxy_kind::http;
            } else if (ascii_iequals(scheme, "socks5") || ascii_iequals(scheme, "socks5h")) {
                kind = proxy_kind::socks5;
            } else {
                return {};
            }
            auto authority = value.substr(separator + 3);
            if (authority.ends_with("/")) {
                authority = authority.substr(0, authority.size() - 1);
            }
            if (authority.find_first_of("/?#\\") != string_view::npos) {
                return {};
            }
            proxy_target route{kind, {}, default_port(kind), {}, {}, tunnel};
            if (const auto at = authority.find('@'); at != string_view::npos) {
                const auto userinfo = authority.substr(0, at);
                const auto colon = userinfo.find(':');
                if (!decode_credentials(userinfo.substr(0, colon), route.username) ||
                    (colon != string_view::npos && !decode_credentials(userinfo.substr(colon + 1), route.password))) {
                    return {};
                }
                authority = authority.substr(at + 1);
            }
            request_target address;
            std::error_code error;
            if (!parse_authority(authority, address, error) || (address.port() && !*address.port())) {
                return {};
            }
            route.host = address.host();
            if (address.port()) {
                route.port = *address.port();
            }
            return route;
        }

        bool bypasses(string_view entry, string_view host, std::uint16_t port) noexcept {
            entry = trim(entry);
            if (entry == "*" || ascii_iequals(entry, host)) {
                return !entry.empty();
            }
            if (entry.empty()) {
                return false;
            }
            if (entry.front() == '[') {
                const auto close = entry.find(']');
                if (close == string_view::npos || !ascii_iequals(entry.substr(1, close - 1), host)) {
                    return false;
                }
                entry = entry.substr(close + 1);
                if (entry.empty()) {
                    return true;
                }
                std::size_t rule_port{};
                return entry.front() == ':' && parse_decimal(entry.substr(1), rule_port) && rule_port == port;
            }
            if (const auto colon = entry.find(':'); colon != string_view::npos) {
                std::size_t rule_port{};
                if (!parse_decimal(entry.substr(colon + 1), rule_port) || rule_port != port) {
                    return false;
                }
                entry = entry.substr(0, colon);
            }
            if (entry.size() > 1 && entry.front() == '.') {
                return ascii_iequals(entry.substr(1), host) ||
                       (host.size() >= entry.size() && ascii_iequals(entry, host.substr(host.size() - entry.size())));
            }
            return ascii_iequals(entry, host);
        }
    }

    proxy_routes::proxy_routes(const core::container::optional<proxy_options> &options) {
        if (!options) {
            return;
        }
        bypass_ = options->no_proxy;
        if (options->use_environment) {
            const auto rules = core::system::get_environment("NO_PROXY");
            if (rules) {
                core::text::string_view remaining{*rules};
                while (!remaining.empty()) {
                    const auto comma = remaining.find(',');
                    if (const auto rule = trim(remaining.substr(0, comma)); !rule.empty()) {
                        bypass_.push_back(core::text::string{rule});
                    }
                    if (comma == core::text::string_view::npos) {
                        break;
                    }
                    remaining = remaining.substr(comma + 1);
                }
            }
        }
        if (!options->host.empty()) {
            auto host = options->host;
            if (host.starts_with("[") && host.ends_with("]")) {
                host = host.substr(1, host.size() - 2);
            }
            explicit_ =
                proxy_target{options->kind,     utility::move(host), options->port ? options->port : default_port(options->kind),
                             options->username, options->password,   options->force_tunnel};
        } else if (options->use_environment) {
            const auto all = core::system::get_environment("ALL_PROXY");
            const auto http = core::system::get_environment("HTTP_PROXY");
            const auto https = core::system::get_environment("HTTPS_PROXY");
            const auto fallback = all ? parse_proxy_url(*all, options->force_tunnel) : optional<proxy_target>{};
            http_ = http && !http->empty() ? parse_proxy_url(*http, options->force_tunnel) : fallback;
            https_ = https && !https->empty() ? parse_proxy_url(*https, options->force_tunnel) : fallback;
        }
    }

    const proxy_target *proxy_routes::select(core::text::string_view scheme, core::text::string_view host,
                                             std::uint16_t port) const noexcept {
        for (const auto &entry: bypass_) {
            if (bypasses(entry, host, port)) {
                return nullptr;
            }
        }
        const auto &route = explicit_ ? explicit_ : (scheme == "https" ? https_ : http_);
        return route ? &*route : nullptr;
    }
}
