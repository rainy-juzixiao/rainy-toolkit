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
#include <rainy/networking/http/url.hpp>
#include <rainy/networking/websocket/implements/base64.hpp>
#include <rainy/networking/websocket/implements/handshake.hpp>
#include <rainy/networking/websocket/implements/permessage_deflate.hpp>
#include <rainy/networking/websocket/implements/sha1.hpp>

namespace rainy::networking::websocket::implements {
    namespace {
        constexpr std::size_t header_limit = 65536;

        char lower_ascii(char ch) noexcept {
            return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
        }

        bool equal_folded(core::text::string_view left, core::text::string_view right) noexcept {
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

        bool token(core::text::string_view value) noexcept {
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

        template <typename Visit>
        bool tokens(core::text::string_view value, Visit visit) {
            while (true) {
                const auto comma = value.find(',');
                auto part = value.substr(0, comma);
                while (!part.empty() && (part.front() == ' ' || part.front() == '\t')) {
                    part = part.substr(1);
                }
                while (!part.empty() && (part.back() == ' ' || part.back() == '\t')) {
                    part = part.substr(0, part.size() - 1);
                }
                if (!token(part)) {
                    return false;
                }
                visit(part);
                if (comma == core::text::string_view::npos) {
                    return true;
                }
                value.remove_prefix(comma + 1);
            }
        }

        struct header_value {
            core::text::string_view text;
            unsigned count{};
        };

        header_value header(const http::header_fields &fields, core::text::string_view key) noexcept {
            header_value found;
            for (const auto &[name, value]: fields) {
                if (equal_folded(name, key)) {
                    found.text = value;
                    ++found.count;
                }
            }
            return found;
        }

        bool connection_upgrade(const http::header_fields &fields) {
            bool found = false;
            for (const auto &[name, value]: fields) {
                if (equal_folded(name, "Connection") &&
                    !tokens(value, [&](core::text::string_view part) { found |= equal_folded(part, "upgrade"); })) {
                    return false;
                }
            }
            return found;
        }

        bool upgrade_headers(const http::header_fields &fields) {
            const auto upgrade = header(fields, "Upgrade");
            return upgrade.count == 1 && equal_folded(upgrade.text, "websocket") && connection_upgrade(fields);
        }

        std::error_code write_http(http::http1::connection &wire, const core::text::string &bytes) {
            std::error_code error;
            const auto count = foundation::io::write(wire, foundation::io::const_buffer{bytes.data(), bytes.size()}, error);
            return !error && count != bytes.size() ? std::make_error_code(std::errc::io_error) : error;
        }

        std::error_code write_response(http::http1::connection &wire, const http::response &reply) {
            std::error_code error;
            const auto bytes = http::http1::encode_response(reply, error);
            return error ? error : write_http(wire, bytes);
        }

        std::error_code reject(http::http1::connection &wire, http::http_code status) {
            http::response reply{status};
            reply.header("Connection", "close");
            if (status == http::http_code::upgrade_required) {
                reply.header("Sec-WebSocket-Version", "13");
            }
            const auto error = write_response(wire, reply);
            return error ? error : std::make_error_code(std::errc::protocol_error);
        }

        std::error_code tls_failure() noexcept {
            using foundation::io::net::implements::make_error_code;
            using foundation::io::net::implements::transport_error;
            return make_error_code(transport_error::tls_failure);
        }

        std::error_code client_handshake(http::http1::connection &wire, const client_tls_options &options,
                                         const core::text::string &host, bool h2 = false) {
#if RAINY_HAS_OPENSSL
            using foundation::io::net::ssl::context;
            using foundation::io::net::ssl::method;
            using foundation::io::net::ssl::verify_mode;
            try {
                context tls(method::tls_client);
                tls.set_alpn_protos({h2 ? "h2" : "http/1.1"});
                tls.set_verify_mode(options.verify_peer ? verify_mode::peer : verify_mode::none);
                if (options.verify_peer) {
                    if (const auto error = foundation::io::net::implements::load_tls_trust(tls, options.ca_file)) {
                        return error;
                    }
                }
                if (const auto error = foundation::io::net::implements::load_tls_identity(tls, options.client_certificate_file,
                                                                                          options.client_private_key_file, false)) {
                    return error;
                }
                return wire.handshake(tls, options.server_name.empty() ? host : options.server_name, options.verify_hostname, {});
            } catch (const std::system_error &) {
                return tls_failure();
            }
#else
            static_cast<void>(wire);
            static_cast<void>(options);
            static_cast<void>(host);
            static_cast<void>(h2);
            return tls_failure();
#endif
        }

        bool offered(const subprotocols &protocols, core::text::string_view value) noexcept {
            for (const auto &protocol: protocols) {
                if (core::text::string_view{protocol} == value) {
                    return true;
                }
            }
            return false;
        }

        rain_fn append_options(const client_options &options, http::header_fields &fields) -> void {
            if (!options.origin.empty()) {
                fields.push_back({"Origin", options.origin});
            }
            if (!options.user_agent.empty()) {
                fields.push_back({"User-Agent", options.user_agent});
            }
            if (!options.authorization.empty()) {
                fields.push_back({"Authorization", options.authorization});
            }
            if (!options.subprotocols.empty()) {
                core::text::string joined;
                for (const auto &protocol: options.subprotocols) {
                    if (!joined.empty()) {
                        joined += ", ";
                    }
                    joined += protocol;
                }
                fields.push_back({"Sec-WebSocket-Protocol", utility::move(joined)});
            }
            append_permessage_deflate_offer(options, fields);
        }

        rain_fn select_protocol(const http::header_fields &headers, const subprotocols &protocols, core::text::string &selected)
            -> bool {
            subprotocols requested;
            for (const auto &[name, value]: headers) {
                if (!equal_folded(name, "Sec-WebSocket-Protocol")) {
                    continue;
                }
                if (!tokens(value, [&](core::text::string_view part) { requested.emplace_back(part); })) {
                    return false;
                }
            }
            if (!valid_protocols(requested)) {
                return false;
            }
            for (const auto &protocol: protocols) {
                if (offered(requested, protocol)) {
                    selected = protocol;
                    break;
                }
            }
            return true;
        }

        http::request_target websocket_target(core::text::string_view url, std::error_code &error) {
            const auto scheme = url.find("://");
            if (scheme == core::text::string_view::npos || url.find('#') != core::text::string_view::npos ||
                (!equal_folded(url.substr(0, scheme), "wss") && !equal_folded(url.substr(0, scheme), "ws"))) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            core::text::string http_url = equal_folded(url.substr(0, scheme), "wss") ? "https" : "http";
            const auto suffix = url.substr(scheme);
            http_url.append(suffix.data(), suffix.size());
            auto target = http::parse_url(http_url, error);
            if (!error && (target.host().empty() || (target.port() && *target.port() == 0))) {
                error = std::make_error_code(std::errc::invalid_argument);
            }
            return target;
        }
    }

    core::text::string accept_key(core::text::string_view key) {
        core::text::string challenge(key);
        challenge += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        return base64(sha1(challenge));
    }

    bool valid_protocols(const subprotocols &protocols) noexcept {
        for (std::size_t i = 0; i < protocols.size(); ++i) {
            if (!token(protocols[i])) {
                return false;
            }
            for (std::size_t j = 0; j < i; ++j) {
                if (protocols[i] == protocols[j]) {
                    return false;
                }
            }
        }
        return true;
    }

    std::error_code configure_server_tls(foundation::io::net::ssl::context &context, const server_tls_options &options,
                                         transport_policy transport) {
#if RAINY_HAS_OPENSSL
        using foundation::io::net::ssl::verify_mode;
        if (options.require_client_certificate && options.ca_file.empty()) {
            return tls_failure();
        }
        if (!options.ca_file.empty()) {
            if (const auto error = foundation::io::net::implements::load_tls_trust(context, options.ca_file)) {
                return error;
            }
        }
        context.set_verify_mode(options.require_client_certificate ? verify_mode::peer | verify_mode::fail_if_no_peer_cert
                                                                   : verify_mode::none);
        if (transport == transport_policy::automatic) {
            context.set_alpn_protos({"h2", "http/1.1"});
        } else {
            context.set_alpn_protos({transport == transport_policy::http_2 ? "h2" : "http/1.1"});
        }
        return foundation::io::net::implements::load_tls_identity(context, options.certificate_chain_file, options.private_key_file,
                                                                  true);
#else
        static_cast<void>(context);
        static_cast<void>(options);
        static_cast<void>(transport);
        return tls_failure();
#endif
    }

    rain_fn connect_and_upgrade(http::http1::connection &wire, const client_options &options, core::text::string_view url,
                                core::text::string &selected, std::uint16_t &status, bool &compressed) -> std::error_code {
        std::error_code error;
        compressed = false;
        auto target = websocket_target(url, error);
        if (error || !valid_protocols(options.subprotocols)) {
            return error ? error : std::make_error_code(std::errc::invalid_argument);
        }
        const bool secure = target.scheme() == "https";
        const auto port = target.port() ? *target.port() : static_cast<std::uint16_t>(secure ? 443 : 80);
        const auto host = target.host();
        target.form(http::request_target_form::origin);
        char nonce[16];
        if (!core::system::system_random(nonce, sizeof(nonce))) {
            return std::make_error_code(std::errc::io_error);
        }
        const auto key = base64({nonce, sizeof(nonce)});
        http::request request{"GET", utility::move(target)};
        request.headers(
            {{"Upgrade", "websocket"}, {"Connection", "Upgrade"}, {"Sec-WebSocket-Key", key}, {"Sec-WebSocket-Version", "13"}});
        auto fields = request.headers();
        append_options(options, fields);
        request.headers(utility::move(fields));
        const auto bytes = http::http1::encode_request(request, error);
        if (error) {
            return error;
        }
        wire.set_deadline(foundation::io::net::implements::after(options.handshake_timeout));
        if ((error = wire.connect(host, port))) {
            return error;
        }
        if (secure) {
            if ((error = client_handshake(wire, options.tls, host))) {
                return error;
            }
            const auto protocol = wire.negotiated_protocol();
            if (!protocol.empty() && protocol != "http/1.1") {
                return std::make_error_code(std::errc::protocol_not_supported);
            }
        }
        if ((error = write_http(wire, bytes))) {
            return error;
        }
        const auto head = wire.input.head(wire, error, header_limit);
        if (error) {
            return error == std::errc::timed_out || error == std::errc::operation_canceled
                       ? error
                       : std::make_error_code(std::errc::protocol_error);
        }
        http::response reply;
        std::size_t length{};
        http::http1::response_framing framing{};
        if (!http::http1::parse_response_head(head, reply, length, framing, "GET", error)) {
            return std::make_error_code(std::errc::protocol_error);
        }
        status = static_cast<std::uint16_t>(reply.status());
        bool accepted = false;
        if (reply.status() != http::http_code::switching_protocols || reply.version() != http::http_version::http_1_1 ||
            !upgrade_headers(reply.headers()) ||
            !client_accepts_permessage_deflate(reply.headers(), options.enable_permessage_deflate, accepted)) {
            return std::make_error_code(std::errc::protocol_error);
        }
        const auto accept = header(reply.headers(), "Sec-WebSocket-Accept");
        const auto protocol = header(reply.headers(), "Sec-WebSocket-Protocol");
        const auto expected = accept_key(key);
        if (accept.count != 1 || accept.text != core::text::string_view{expected} || protocol.count > 1 ||
            (protocol.count == 1 && !offered(options.subprotocols, protocol.text))) {
            return std::make_error_code(std::errc::protocol_error);
        }
        if (protocol.count == 1) {
            selected = protocol.text;
        }
        compressed = accepted;
        return {};
    }

    rain_fn accept_upgrade(http::http1::connection &wire, const subprotocols &protocols, http::request &request,
                           core::text::string &selected, bool enable_permessage_deflate, bool *compressed) -> std::error_code {
        std::error_code error;
        const auto head = wire.input.head(wire, error, header_limit);
        if (error) {
            return error == std::errc::message_size ? reject(wire, http::http_code::bad_request) : error;
        }
        std::size_t length{};
        bool chunked{};
        if (!http::http1::parse_request_head(head, request, length, chunked, error) || request.method() != "GET" ||
            request.version() != http::http_version::http_1_1 || length != 0 || chunked || !upgrade_headers(request.headers())) {
            return reject(wire, http::http_code::bad_request);
        }
        const auto version = header(request.headers(), "Sec-WebSocket-Version");
        if (version.count != 1 || version.text != "13") {
            return reject(wire, http::http_code::upgrade_required);
        }
        const auto key = header(request.headers(), "Sec-WebSocket-Key");
        if (key.count != 1 || !valid_key(key.text)) {
            return reject(wire, http::http_code::bad_request);
        }
        if (!select_protocol(request.headers(), protocols, selected)) {
            return reject(wire, http::http_code::bad_request);
        }
        const bool accepted = server_accepts_permessage_deflate(request.headers(), enable_permessage_deflate);
        if (compressed) {
            *compressed = accepted;
        }
        http::response reply{http::http_code::switching_protocols};
        reply.header("Upgrade", "websocket").header("Connection", "Upgrade").header("Sec-WebSocket-Accept", accept_key(key.text));
        if (!selected.empty()) {
            reply.header("Sec-WebSocket-Protocol", selected);
        }
        if (accepted) {
            reply.header("Sec-WebSocket-Extensions", permessage_deflate_response());
        }
        return write_response(wire, reply);
    }

    rain_fn connect_h2_tls(http::http1::connection &wire, const client_options &options, core::text::string_view url,
                           http::request_target &target, bool &fallback, foundation::io::net::implements::deadline limit)
        -> std::error_code {
        std::error_code error;
        target = websocket_target(url, error);
        if (error || !valid_protocols(options.subprotocols)) {
            return error ? error : std::make_error_code(std::errc::invalid_argument);
        }
        if (target.scheme() != "https") {
            fallback = true;
            return std::make_error_code(std::errc::protocol_not_supported);
        }
        const auto port = target.port() ? *target.port() : static_cast<std::uint16_t>(443);
        wire.set_deadline(limit);
        if ((error = wire.connect(target.host(), port)) || (error = client_handshake(wire, options.tls, target.host(), true))) {
            return error;
        }
        if (wire.negotiated_protocol() != "h2") {
            fallback = true;
            return std::make_error_code(std::errc::protocol_not_supported);
        }
        return {};
    }

    bool build_h2_request(const client_options &options, const http::request_target &target, http::header_fields &fields) {
        http::header_fields headers{{"sec-websocket-version", "13"}};
        append_options(options, headers);
        return http::http2::encode_connect_fields(target, "websocket", headers, fields);
    }

    rain_fn validate_h2_response(const http::header_fields &fields, const subprotocols &protocols, core::text::string &selected,
                                 bool offered_permessage_deflate, bool &compressed) -> bool {
        const auto protocol = header(fields, "sec-websocket-protocol");
        bool accepted = false;
        if (!client_accepts_permessage_deflate(fields, offered_permessage_deflate, accepted) ||
            header(fields, "sec-websocket-accept").count != 0 || header(fields, "sec-websocket-key").count != 0 ||
            header(fields, "upgrade").count != 0 || protocol.count > 1 ||
            (protocol.count == 1 && !offered(protocols, protocol.text))) {
            return false;
        }
        if (protocol.count == 1) {
            selected = protocol.text;
        }
        compressed = accepted;
        return true;
    }

    rain_fn accept_h2_upgrade(http::http2::stream_channel &channel, const subprotocols &protocols, core::text::string &selected,
                              bool enable_permessage_deflate, bool *compressed) -> bool {
        const auto &fields = channel.headers();
        const auto version = header(fields, "sec-websocket-version");
        if (version.count != 1 || version.text != "13" || header(fields, "sec-websocket-key").count != 0 ||
            header(fields, "sec-websocket-accept").count != 0 || !select_protocol(fields, protocols, selected)) {
            channel.reject(http::http_code::bad_request);
            return false;
        }
        const bool accepted = server_accepts_permessage_deflate(fields, enable_permessage_deflate);
        if (compressed) {
            *compressed = accepted;
        }
        http::header_fields reply;
        if (!selected.empty()) {
            reply.push_back({"sec-websocket-protocol", selected});
        }
        if (accepted) {
            reply.push_back({"sec-websocket-extensions", permessage_deflate_response()});
        }
        return channel.accept(utility::move(reply));
    }

}
