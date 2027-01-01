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
#include <rainy/core/mechanism/pattern_matching.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/cookie_jar.hpp>
#include <rainy/networking/http/implements/compression.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/reactor.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http {
    struct client::state {
        client_options options;
        request_target base;
        std::error_code base_error;
        std::error_code backend_error;
        core::memory::nebula_ptr<implements::client_backend> backend;
        cookie_jar cookies;
    };

    client::client() : client(client_options{}) {
    }

    client::client(client_options options) : client({}, utility::move(options)) {
    }

    client::client(core::text::string_view base_url, client_options options) : state_(core::memory::make_shared<state>()) {
        if (!base_url.empty()) {
            state_->base = parse_url(base_url, state_->base_error);
            if (!state_->base_error && state_->base.host().empty()) {
                state_->base_error = std::make_error_code(std::errc::invalid_argument);
            }
        }
        state_->backend = implements::protocols().make_client({}, {}, 0, options, state_->backend_error);
        state_->options = utility::move(options);
    }

    client::~client() = default;
    client::client(client &&right) noexcept = default;
    client &client::operator=(client &&right) noexcept = default;

    namespace {
        request make_request(core::text::string_view method, request_target target, const header_fields &headers,
                             core::text::string_view body = {}, core::text::string_view content_type = {}) {
            auto fields = headers;
            if (!content_type.empty()) {
                for (auto field = fields.begin(); field != fields.end();) {
                    if (field->name.to_lower_copy() == "content-type") {
                        field = fields.erase(field);
                    } else {
                        ++field;
                    }
                }
                fields.push_back({"Content-Type", core::text::string(content_type)});
            }
            request message(method, utility::move(target));
            message.headers(utility::move(fields)).body(body);
            return message;
        }

        core::text::string_view view(const core::text::string &text) noexcept {
            return {text.data(), text.size()};
        }

        core::text::string normalize_path(core::text::string_view path) {
            core::collections::vector<core::text::string_view> segments;
            path = path.substr(1);
            for (;;) {
                const auto slash = path.find('/');
                const auto segment = path.substr(0, slash);
                if (segment == "..") {
                    if (!segments.empty()) {
                        segments.pop_back();
                    }
                } else if (segment != ".") {
                    segments.push_back(segment);
                }
                if (slash == core::text::string_view::npos) {
                    if (segment == ".." || segment == ".") {
                        segments.push_back({});
                    }
                    break;
                }
                path = path.substr(slash + 1);
            }
            core::text::string normalized;
            for (const auto segment: segments) {
                normalized += '/';
                if (!segment.empty()) {
                    normalized.append(segment.data(), segment.size());
                }
            }
            return normalized.empty() ? core::text::string{"/"} : normalized;
        }

        request_target resolve_reference(core::text::string_view location, const request_target &base, std::error_code &error) {
            using core::text::string_view;
            location = location.substr(0, location.find('#'));
            const auto separator = location.find_first_of("/?:");
            if (separator != string_view::npos && location[separator] == ':') {
                return parse_url(location, error);
            }
            if (base.host().empty()) {
                return parse_url(location, error);
            }
            if (location.substr(0, 2) == "//") {
                auto absolute = base.scheme();
                absolute += ':';
                absolute.append(location.data(), location.size());
                return parse_url(view(absolute), error);
            }
            if (location.empty()) {
                error.clear();
                return base;
            }
            core::text::string reference;
            if (location.front() != '/') {
                auto path = view(base.path());
                if (path.empty()) {
                    path = "/";
                }
                reference = core::text::string(location.front() == '?' ? path : path.substr(0, path.rfind('/') + 1));
            }
            reference.append(location.data(), location.size());
            auto target = parse_url(view(reference), error);
            if (!error) {
                const auto normalized = normalize_path(view(target.path()));
                target.path(view(normalized)).scheme(view(base.scheme())).host(view(base.host())).port(base.port());
            }
            return target;
        }

        bool same_origin(const request_target &left, const request_target &right) {
            const auto port = [](const request_target &target) {
                return target.port() ? *target.port() : static_cast<unsigned short>(target.scheme() == "https" ? 443 : 80);
            };
            return left.scheme() == right.scheme() && port(left) == port(right) &&
                   left.host().to_lower_copy() == right.host().to_lower_copy();
        }

        bool redirect_with_get(http_code status, core::text::string_view method) {
            using namespace rainy::core::mechanism::pattern_matching;

            return match(status,
                         method)((pattern | ds(http_code::see_other, not_("HEAD"))) = [] { return true; },
                                 (pattern | ds(or_(http_code::moved_permanently, http_code::found), "POST")) = [] { return true; },
                                 (pattern | _) = [] { return false; });
        }

        bool is_redirect(http_code status) {
            return status == http_code::moved_permanently || status == http_code::found || status == http_code::see_other ||
                   status == http_code::temporary_redirect || status == http_code::permanent_redirect;
        }

        result send_url(client &agent, core::text::string_view method, core::text::string_view url, const header_fields &headers,
                        core::text::string_view body = {}, core::text::string_view content_type = {}) {
            request_target target;
            target.path(url);
            if (method == "OPTIONS" && url == "*") {
                target.form(request_target_form::asterisk);
            }
            return agent.send(make_request(method, utility::move(target), headers, body, content_type));
        }
    }

    result client::get(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "GET", url, headers);
    }

    result client::head(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "HEAD", url, headers);
    }

    result client::post(core::text::string_view url, core::text::string_view body, core::text::string_view content_type,
                        const header_fields &headers) {
        return send_url(*this, "POST", url, headers, body, content_type);
    }

    result client::put(core::text::string_view url, core::text::string_view body, core::text::string_view content_type,
                       const header_fields &headers) {
        return send_url(*this, "PUT", url, headers, body, content_type);
    }

    result client::patch(core::text::string_view url, core::text::string_view body, core::text::string_view content_type,
                         const header_fields &headers) {
        return send_url(*this, "PATCH", url, headers, body, content_type);
    }

    result client::delete_(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "DELETE", url, headers);
    }

    result client::options(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "OPTIONS", url, headers);
    }

    result client::send(const request &message) {
        return send_impl(message, nullptr);
    }

    result client::send(const request &message, body_sink sink) {
        return send_impl(message, &sink);
    }

    rain_fn client::send_impl(const request &message, body_sink *sink) -> result {
        if (!state_ || !state_->backend) {
            return state_ && state_->backend_error ? state_->backend_error : std::make_error_code(std::errc::protocol_not_supported);
        }
#if !RAINY_HAS_COMPRESSION
        if (state_->options.auto_decompress) {
            return std::make_error_code(std::errc::protocol_not_supported);
        }
#endif
        if (message.version() == http_version::http_3 && state_->options.protocol != protocol_policy::http_3_only) {
            return std::make_error_code(std::errc::protocol_not_supported);
        }
        const auto limit = foundation::io::net::implements::after(state_->options.timeout);
        if (message.version() == http_version::http_2 && state_->options.protocol == protocol_policy::http_1_1_only) {
            return std::make_error_code(std::errc::protocol_not_supported);
        }

        request outgoing = message;
        bool explicit_cookie = false;
        for (const auto &field: message.headers()) {
            if (implements::ascii_iequals(field.name, "Cookie")) {
                explicit_cookie = true;
                break;
            }
        }
        const auto proxy_authorization = [](const header_field &field) {
            return implements::ascii_iequals(field.name, "Proxy-Authorization");
        };
        if (core::algorithm::any_of(message.headers().begin(), message.headers().end(), proxy_authorization)) {
            header_fields origin_headers;
            for (const auto &field: message.headers()) {
                if (!proxy_authorization(field)) {
                    origin_headers.push_back(field);
                }
            }
            outgoing.headers(utility::move(origin_headers));
        }
        auto target = message.target();
        std::error_code error;
        if (target.host().empty()) {
            if (!target.scheme().empty() || target.port() || target.form() == request_target_form::absolute ||
                target.form() == request_target_form::authority) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            if (state_->base_error && view(target.path()).find(':') == core::text::string_view::npos) {
                return state_->base_error;
            }
            if (!target.query().empty()) {
                auto path = target.path();
                path += '?';
                path += target.query();
                target = resolve_reference(view(path), state_->base, error);
            } else if (target.form() == request_target_form::asterisk && !state_->base.host().empty()) {
                target.scheme(view(state_->base.scheme())).host(view(state_->base.host())).port(state_->base.port());
            } else {
                target = resolve_reference(view(target.path()), state_->base, error);
            }
            if (error || target.host().empty()) {
                return error ? error : std::make_error_code(std::errc::invalid_argument);
            }
        }
        if (state_->options.auto_decompress) {
            bool accept_encoding_written = false;
            for (const auto &field: outgoing.headers()) {
                if (implements::ascii_iequals(field.name, "Accept-Encoding")) {
                    accept_encoding_written = true;
                    break;
                }
            }
            if (!accept_encoding_written) {
                auto fields = outgoing.headers();
                fields.push_back({"Accept-Encoding", "gzip"});
                outgoing.headers(utility::move(fields));
            }
        }
        for (std::size_t redirects = 0;; ++redirects) {
            const auto scheme = target.scheme().empty() ? core::text::string{"http"} : target.scheme().to_lower_copy();
            target.scheme(view(scheme));
            if (target.form() == request_target_form::absolute) {
                target.form(request_target_form::origin);
            }
            if (target.form() == request_target_form::origin && target.path().empty()) {
                target.path("/");
            }
            outgoing.target(target);
            if (state_->options.enable_cookies) {
                header_fields headers;
                for (const auto &field: outgoing.headers()) {
                    if (!implements::ascii_iequals(field.name, "Cookie")) {
                        headers.push_back(field);
                    }
                }
                if (redirects == 0 && explicit_cookie) {
                    for (const auto &field: message.headers()) {
                        if (implements::ascii_iequals(field.name, "Cookie")) {
                            headers.push_back(field);
                        }
                    }
                } else {
                    auto cookie = state_->cookies.header(target);
                    if (!cookie.empty()) {
                        headers.push_back({"Cookie", utility::move(cookie)});
                    }
                }
                outgoing.headers(utility::move(headers));
            }
            const auto policy = state_->options.redirects;
            const auto location_of = [](const response &value) -> core::text::string_view {
                for (const auto &field: value.headers()) {
                    if (field.name.to_lower_copy() == "location") {
                        return view(field.value);
                    }
                }
                return {};
            };
            const auto followable = [&](const response &value) -> bool {
                if (policy == redirect_policy::never || !is_redirect(value.status())) {
                    return false;
                }
                const auto location = location_of(value);
                if (location.empty()) {
                    return false;
                }
                std::error_code destination_error;
                const auto destination = resolve_reference(location, target, destination_error);
                return !destination_error && (policy == redirect_policy::always || same_origin(target, destination));
            };
            core::text::string collected;
            bool decoding = false;
#if RAINY_HAS_COMPRESSION
            std::size_t decoded_total = 0;
            core::memory::nebula_ptr<implements::inflate_stream> inflater;
            const auto ensure_inflater = [&]() -> std::error_code {
                if (inflater) {
                    return {};
                }
                try {
                    inflater = core::memory::make_nebula<implements::inflate_stream>(implements::gzip_window_bits);
                } catch (...) {
                    return std::make_error_code(std::errc::not_enough_memory);
                }
                return inflater ? inflater->error() : std::make_error_code(std::errc::not_enough_memory);
            };
#endif
            body_sink output = [&](const core::text::string_view bytes) -> std::error_code {
                if (sink) {
                    return implements::push_body(*sink, bytes);
                }
                const auto limit_size = decoding ? state_->options.max_decoded_body_size : state_->options.max_response_body_size;
                return implements::append_body(collected, bytes, limit_size ? limit_size : collected.max_size());
            };
#if RAINY_HAS_COMPRESSION
            body_sink decoding_sink = [&](const core::text::string_view bytes) -> std::error_code {
                if (!decoding) {
                    return output(bytes);
                }
                if (const auto error = ensure_inflater()) {
                    return error;
                }
                return inflater->write(bytes, output, state_->options.max_decoded_body_size, decoded_total);
            };
#endif
            implements::select_body_sink select = [&](const response &value) -> body_sink * {
                if (followable(value)) {
                    return nullptr;
                }
                if (!state_->options.auto_decompress) {
                    return sink;
                }
#if RAINY_HAS_COMPRESSION
                const auto status = static_cast<unsigned int>(value.status());
                bool content_range = false;
                for (const auto &field: value.headers()) {
                    if (implements::ascii_iequals(field.name, "Content-Range")) {
                        content_range = true;
                        break;
                    }
                }
                decoding = message.method() != "HEAD" && status >= 200 && status != 204 && status != 205 && status != 206 &&
                           status != 304 && !content_range && implements::response_uses_single_gzip(value);
                return &decoding_sink;
#else
                return sink;
#endif
            };
            auto reply = state_->options.auto_decompress
                             ? state_->backend->send(outgoing, select, limit)
                             : (sink ? state_->backend->send(outgoing, select, limit) : state_->backend->send(outgoing, limit));
            if (reply && state_->options.enable_cookies) {
                for (const auto &field: reply->headers()) {
                    if (implements::ascii_iequals(field.name, "Set-Cookie")) {
                        state_->cookies.store(target, view(field.value));
                    }
                }
            }
            if (reply && state_->options.auto_decompress && !followable(*reply)) {
#if RAINY_HAS_COMPRESSION
                if (decoding) {
                    if (const auto error = ensure_inflater()) {
                        return error;
                    }
                    if (const auto error = inflater->finish(output, state_->options.max_decoded_body_size, decoded_total)) {
                        return error;
                    }
                    implements::remove_consumed_content_encoding(*reply);
                }
#endif
                if (!sink) {
                    (*reply).body(collected);
                }
            }
            if (!reply || policy == redirect_policy::never || !is_redirect(reply->status())) {
                return reply;
            }
            const auto location = location_of(*reply);
            if (location.empty()) {
                return reply;
            }
            auto destination = resolve_reference(location, target, error);
            if (error) {
                return error;
            }
            const bool same = same_origin(target, destination);
            if (!same && policy == redirect_policy::same_origin) {
                return reply;
            }
            if (implements::body_access::upload(outgoing)) {
                return std::make_error_code(std::errc::protocol_not_supported);
            }
            if (redirects >= state_->options.max_redirects) {
                return std::make_error_code(std::errc::too_many_symbolic_link_levels);
            }
            const bool use_get = redirect_with_get(reply->status(), outgoing.method());
            header_fields headers;
            for (const auto &field: outgoing.headers()) {
                const auto name = field.name.to_lower_copy();
                if (name == "host" || (!same && (name == "authorization" || name == "cookie")) ||
                    (use_get &&
                     (name == "content-length" || name == "content-type" || name == "transfer-encoding" || name == "expect"))) {
                    continue;
                }
                headers.push_back(field);
            }
            if (use_get) {
                outgoing.method("GET").body({});
            }
            outgoing.headers(utility::move(headers));
            target = utility::move(destination);
        }
    }

    void client::close_idle_connections() noexcept {
        if (state_ && state_->backend) {
            state_->backend->close_idle();
        }
    }

    rain_fn client::clear_cookies() noexcept -> void {
        if (state_) {
            state_->cookies.clear();
        }
    }

    rain_fn client::http2_snapshot() const noexcept -> http2_statistics {
        if (!state_ || !state_->backend) {
            return {};
        }
        return state_->backend->http2_snapshot();
    }
}

#if RAINY_HAS_CXX20
namespace rainy::networking::http {

    rain_fn client::async_send(request message) -> async_result {
        auto [pending, resolve, reject] = async_result::make();
        try {
            const bool accepted = implements::reactor::submit(
                [shared = state_, message = utility::move(message), resolve, reject]() mutable {
                    try {
                        client agent(utility::move(shared));
                        resolve(agent.send(message));
                    } catch (...) {
                        reject(std::current_exception());
                    }
                },
                [reject]() mutable { reject(std::current_exception()); });
            if (!accepted) {
                resolve(result{std::make_error_code(std::errc::resource_unavailable_try_again)});
            }
        } catch (...) {
            reject(std::current_exception());
        }
        return pending;
    }

    rain_fn client::async_get(core::text::string_view url, const header_fields &headers) -> async_result {
        request_target target;
        target.path(url);
        return async_send(make_request("GET", utility::move(target), headers, {}, {}));
    }

    rain_fn client::async_post(core::text::string_view url, core::text::string_view body, core::text::string_view type,
                               const header_fields &headers) -> async_result {
        request_target target;
        target.path(url);
        return async_send(make_request("POST", utility::move(target), headers, body, type));
    }
}
#endif
