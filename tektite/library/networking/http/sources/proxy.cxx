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
#include <rainy/foundation/io/network/internet/address.hpp>
#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/networking/http/implements/proxy.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::implements {
    namespace {
        using core::text::string;
        using core::text::string_view;
        using foundation::io::net::implements::deadline_stream;

        std::error_code send_bytes(deadline_stream &wire, string_view bytes) {
            std::error_code error;
            const auto written = foundation::io::write(wire, foundation::io::const_buffer{bytes.data(), bytes.size()}, error);
            if (written != bytes.size() && !error) {
                return std::make_error_code(std::errc::protocol_error);
            }
            return error;
        }

        std::error_code read_bytes(deadline_stream &wire, char *bytes, std::size_t count) {
            for (std::size_t i = 0; i < count; ++i) {
                std::error_code error;
                if (wire.read_some(foundation::io::mutable_buffer{bytes + i, 1}, error) != 1 || error) {
                    return std::make_error_code(error == std::errc::timed_out ? std::errc::timed_out : std::errc::protocol_error);
                }
            }
            return {};
        }

        string proxy_authority(string_view host, std::uint16_t port) {
            string authority;
            if (host.find(':') != string_view::npos && !host.starts_with("[")) {
                authority += '[';
                authority.append(host.data(), host.size());
                authority += ']';
            } else {
                authority = host;
            }
            authority += ':';
            authority += decimal_string(port);
            return authority;
        }

        std::error_code http_connect(deadline_stream &wire, const proxy_target &proxy, string_view host, std::uint16_t port) {
            const auto authority = proxy_authority(host, port);
            request_target target;
            std::error_code error;
            if (!parse_authority(authority, target, error) || !target.port() || *target.port() != port ||
                target.host().find('\\') != string::npos) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            string request{"CONNECT "};
            request += authority;
            request += " HTTP/1.1\r\nHost: ";
            request += authority;
            request += "\r\n";
            if (proxy.has_credentials()) {
                request += "Proxy-Authorization: ";
                request += proxy_authorization(proxy);
                request += "\r\n";
            }
            request += "\r\n";
            if (const auto write = send_bytes(wire, request)) {
                return write;
            }
            string head;
            for (std::size_t i = 0; i < 65536; ++i) {
                char value{};
                if (const auto read = read_bytes(wire, &value, 1)) {
                    return read;
                }
                head += value;
                if (!head.ends_with("\r\n\r\n")) {
                    continue;
                }
                response reply;
                std::size_t length{};
                http1::response_framing framing{};
                if (!http1::parse_response_head(head, reply, length, framing, "CONNECT", error)) {
                    break;
                }
                if (reply.status() == http_code::ok) {
                    return {};
                }
                if (reply.status() == http_code::proxy_authentication_required) {
                    return std::make_error_code(std::errc::permission_denied);
                }
                if (static_cast<unsigned>(reply.status()) >= 200 || reply.status() == http_code::switching_protocols) {
                    break;
                }
                head.clear();
            }
            return std::make_error_code(std::errc::protocol_error);
        }

        std::error_code socks_login(deadline_stream &wire, const proxy_target &proxy) {
            const bool credentials = proxy.has_credentials();
            if (const auto error =
                    send_bytes(wire, credentials ? string_view{"\x05\x02\x02\x00", 4} : string_view{"\x05\x01\x00", 3})) {
                return error;
            }
            char reply[2]{};
            if (const auto error = read_bytes(wire, reply, sizeof(reply))) {
                return error;
            }
            if (reply[0] != 5) {
                return std::make_error_code(std::errc::protocol_error);
            }
            if (reply[1] == 0) {
                return {};
            }
            if (reply[1] != 2 || !credentials || proxy.username.empty() || proxy.password.empty() || proxy.username.size() > 255 ||
                proxy.password.size() > 255) {
                return std::make_error_code(std::errc::permission_denied);
            }
            string authentication(1, '\x01');
            authentication += static_cast<char>(proxy.username.size());
            authentication += proxy.username;
            authentication += static_cast<char>(proxy.password.size());
            authentication += proxy.password;
            if (const auto error = send_bytes(wire, authentication)) {
                return error;
            }
            if (const auto error = read_bytes(wire, reply, sizeof(reply))) {
                return error;
            }
            return reply[0] == 1 && reply[1] == 0 ? std::error_code{} : std::make_error_code(std::errc::permission_denied);
        }

        std::error_code socks_reply(deadline_stream &wire) {
            char reply[4]{};
            if (const auto error = read_bytes(wire, reply, sizeof(reply))) {
                return error;
            }
            if (reply[0] != 5 || reply[2] != 0) {
                return std::make_error_code(std::errc::protocol_error);
            }
            switch (static_cast<unsigned char>(reply[1])) {
                case 0:
                    break;
                case 2:
                    return std::make_error_code(std::errc::permission_denied);
                case 3:
                case 4:
                    return std::make_error_code(std::errc::host_unreachable);
                case 5:
                    return std::make_error_code(std::errc::connection_refused);
                case 6:
                    return std::make_error_code(std::errc::timed_out);
                case 7:
                case 8:
                    return std::make_error_code(std::errc::operation_not_supported);
                default:
                    return std::make_error_code(std::errc::protocol_error);
            }
            char bound[257];
            std::size_t length{};
            switch (reply[3]) {
                case 1:
                    length = 4;
                    break;
                case 4:
                    length = 16;
                    break;
                case 3:
                    if (const auto error = read_bytes(wire, bound, 1)) {
                        return error;
                    }
                    length = static_cast<unsigned char>(bound[0]);
                    if (length == 0) {
                        return std::make_error_code(std::errc::protocol_error);
                    }
                    break;
                default:
                    return std::make_error_code(std::errc::protocol_error);
            }
            return read_bytes(wire, bound, length + 2);
        }

        std::error_code socks_connect(deadline_stream &wire, const proxy_target &proxy, string_view host, std::uint16_t port) {
            using foundation::io::net::ip::make_address_v4;
            using foundation::io::net::ip::make_address_v6;
            if (host.starts_with("[") && host.ends_with("]")) {
                host = host.substr(1, host.size() - 2);
            }
            if (host.empty() || host.size() > 255 || !is_target_text(host) || host.find_first_of("@/?\\") != string_view::npos) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            string command{"\x05\x01\x00", 3};
            std::error_code error;
            if (const auto address = make_address_v4(host, error); !error) {
                const auto bytes = address.to_bytes();
                command += '\x01';
                command.append(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            } else if (const auto address = make_address_v6(host, error); !error) {
                const auto bytes = address.to_bytes();
                command += '\x04';
                command.append(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            } else {
                command += '\x03';
                command += static_cast<char>(host.size());
                command.append(host.data(), host.size());
            }
            command += static_cast<char>(port >> 8);
            command += static_cast<char>(port & 255);
            if (const auto auth = socks_login(wire, proxy)) {
                return auth;
            }
            if (const auto write = send_bytes(wire, command)) {
                return write;
            }
            return socks_reply(wire);
        }
    }

    string proxy_authorization(const proxy_target &proxy) {
        constexpr string_view alphabet{"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"};
        string credentials = proxy.username;
        credentials += ':';
        credentials += proxy.password;
        string encoded{"Basic "};
        for (std::size_t i = 0; i < credentials.size();) {
            const auto remaining = credentials.size() - i;
            const auto first = static_cast<unsigned char>(credentials[i++]);
            const auto second = remaining > 1 ? static_cast<unsigned char>(credentials[i++]) : 0;
            const auto third = remaining > 2 ? static_cast<unsigned char>(credentials[i++]) : 0;
            encoded += alphabet[first >> 2];
            encoded += alphabet[((first & 3) << 4) | (second >> 4)];
            encoded += remaining > 1 ? alphabet[((second & 15) << 2) | (third >> 6)] : '=';
            encoded += remaining > 2 ? alphabet[third & 63] : '=';
        }
        return encoded;
    }

    std::error_code connect_proxy(deadline_stream &wire, const proxy_target &proxy, string_view host, std::uint16_t port,
                                  bool tunnel) {
        if (proxy.host.empty() || !is_target_text(proxy.host) || proxy.host.find_first_of("@/?\\") != string::npos ||
            (proxy.kind != proxy_kind::http && proxy.kind != proxy_kind::socks5)) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        if (const auto error = wire.connect(proxy.host, proxy.port)) {
            if (error == std::errc::connection_refused || error == std::errc::timed_out) {
                return error;
            }
            return std::make_error_code(std::errc::not_connected);
        }
        if (proxy.kind == proxy_kind::socks5) {
            return socks_connect(wire, proxy, host, port);
        }
        return tunnel ? http_connect(wire, proxy, host, port) : std::error_code{};
    }
}
