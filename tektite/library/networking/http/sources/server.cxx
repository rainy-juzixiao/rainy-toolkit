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
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/implements/compression.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/reactor.hpp>
#include <rainy/networking/http/server.hpp>

namespace rainy::networking::http::implements {
#if RAINY_HAS_CXX20
    namespace {
        using route_result = foundation::coroutine::promise<response>;
        thread_local core::collections::vector<route_result> late_routes;

        rain_fn invoke_route(core::memory::shared_ptr<server::async_handler> handler, request input)
            -> foundation::coroutine::task<response> {
            // The coroutine frame owns both references used by the user task.
            co_return co_await (*handler)(input);
        }
    }
#endif

    rain_fn route_worker::start(reactor::operation job) -> void {
        thread_.start([this, job = utility::move(job)]() mutable {
            {
                auto run = utility::move(job);
                run();
            }
#if RAINY_HAS_CXX20
            if (!late_routes.empty()) {
                // After this publication the server may destroy the worker handle.
                status_.store(status::draining);
                while (!late_routes.empty()) {
                    try {
                        if (!foundation::coroutine::flush()) {
                            foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{10});
                        }
                    } catch (...) {
                        // Continue servicing the other pending continuations.
                    }
                    for (auto it = late_routes.begin(); it != late_routes.end();) {
                        if (it->is_pending()) {
                            ++it;
                        } else {
                            it = late_routes.erase(it);
                        }
                    }
                }
                return;
            }
#endif
            status_.store(status::finished);
        });
    }

    rain_fn route_worker::join() -> void {
        while (status_.load() == status::running) {
            if (reactor::active()) {
                reactor::suspend();
            } else {
                foundation::concurrency::this_thread::yield();
            }
        }
        if (status_.load() == status::draining) {
            thread_.detach();
        } else {
            thread_.join();
        }
    }

    using filters = core::collections::vector<core::memory::shared_ptr<server::middleware>>;

    enum class route_match_kind {
        exact,
        required_parameter,
        optional_parameter,
        wildcard
    };

    struct route_entry {
        core::text::string method;
        core::text::string pattern;
        server::handler_type handler;
        route_match_kind kind;
        filters local;
    };

    using route_ptr = core::memory::shared_ptr<route_entry>;
    using route_table = core::collections::vector<route_ptr>;

    static rain_fn view(const core::text::string &text) noexcept -> core::text::string_view {
        return {text.data(), text.size()};
    }

    rain_fn is_parameter(const core::text::string_view part) noexcept -> bool {
        return part.size() > 2 && part.front() == '{' && part.back() == '}';
    }

    rain_fn is_optional_parameter(const core::text::string_view part) noexcept -> bool {
        return part.size() > 3 && part.front() == '{' && part.back() == '}' && part[part.size() - 2] == '?';
    }

    rain_fn is_wildcard_pattern(const core::text::string_view pattern) noexcept -> bool {
        return pattern == "*" || pattern.ends_with("/*");
    }

    rain_fn trailing_optional(const core::text::string_view pattern) noexcept -> bool {
        const auto slash = pattern.rfind('/');
        return is_optional_parameter(slash == core::text::string_view::npos ? pattern : pattern.substr(slash + 1));
    }

    rain_fn has_parameter(core::text::string_view pattern) -> bool {
        for (;;) {
            const auto slash = pattern.find('/');
            if (pattern == "*" || is_parameter(pattern.substr(0, slash))) {
                return true;
            }
            if (slash == core::text::string_view::npos) {
                return false;
            }
            pattern = pattern.substr(slash + 1);
        }
    }

    rain_fn classify_route(const core::text::string_view pattern) -> route_match_kind {
        if (is_wildcard_pattern(pattern)) {
            return route_match_kind::wildcard;
        }
        if (!has_parameter(pattern)) {
            return route_match_kind::exact;
        }
        return trailing_optional(pattern) ? route_match_kind::optional_parameter : route_match_kind::required_parameter;
    }

    rain_fn match_path(core::text::string_view pattern, core::text::string_view path, header_fields &parameters) -> bool {
        const auto original_pattern = pattern;
        const auto original_path = path;
        for (;;) {
            if (pattern == "*") {
                parameters.push_back({"*", core::text::string(path)});
                return true;
            }
            const auto next_pattern = pattern.find('/');
            const auto next_path = path.find('/');
            const auto part = pattern.substr(0, next_pattern);
            const auto value = path.substr(0, next_path);
            if (is_optional_parameter(part) && next_pattern == core::text::string_view::npos) {
                if (next_path != core::text::string_view::npos) {
                    return false;
                }
                if (value.empty()) {
                    return original_path == "/" && original_pattern.size() == part.size() + 1 && original_pattern.front() == '/';
                }
                parameters.push_back({core::text::string(part.substr(1, part.size() - 3)), core::text::string(value)}); // NOLINT
                return true;
            }
            if (is_parameter(part)) {
                if (value.empty()) {
                    return false;
                }
                parameters.push_back({core::text::string(part.substr(1, part.size() - 2)), core::text::string(value)}); // NOLINT
            } else if (part != value) {
                return false;
            }
            if (next_pattern == core::text::string_view::npos || next_path == core::text::string_view::npos) {
                if (next_pattern != core::text::string_view::npos && next_path == core::text::string_view::npos) {
                    const auto remaining = pattern.substr(next_pattern + 1);
                    return remaining.find('/') == core::text::string_view::npos && is_optional_parameter(remaining);
                }
                return next_pattern == next_path;
            }
            pattern = pattern.substr(next_pattern + 1);
            path = path.substr(next_path + 1);
        }
    }

    rain_fn remember_method(core::collections::vector<core::text::string> &methods, const core::text::string &method) -> void {
        for (const auto &existing: methods) {
            if (existing == method) {
                return;
            }
        }
        methods.emplace_back(method);
    }

    rain_fn dispatch_request(const route_table &routes, const request &message, header_fields &parameters, route_ptr &selected)
        -> response {
        const auto path = view(message.target().path());
        int best = static_cast<int>(route_match_kind::wildcard) + 1;
        for (const auto &entry: routes) {
            const auto rank = static_cast<int>(entry->kind);
            if (rank >= best) {
                continue;
            }
            header_fields ignored;
            const bool matched = entry->kind == route_match_kind::exact ? view(entry->pattern) == path
                                                                        : match_path(view(entry->pattern), path, ignored);
            if (matched) {
                best = rank;
            }
        }
        if (best > static_cast<int>(route_match_kind::wildcard)) {
            return response{http_code::not_found};
        }
        route_ptr fallback;
        header_fields fallback_params;
        core::collections::vector<core::text::string> allowed;
        for (const auto &entry: routes) {
            if (static_cast<int>(entry->kind) != best) {
                continue;
            }
            header_fields matched_params;
            if (entry->kind == route_match_kind::exact) {
                if (view(entry->pattern) != path) {
                    continue;
                }
            } else if (!match_path(view(entry->pattern), path, matched_params)) {
                continue;
            }
            if (entry->method == message.method()) {
                selected = entry;
                parameters = utility::move(matched_params);
                return {};
            }
            if (message.method() == "HEAD" && entry->method == "GET" && !fallback) {
                fallback = entry;
                fallback_params = utility::move(matched_params);
            }
            remember_method(allowed, entry->method);
            if (entry->method == "GET") {
                remember_method(allowed, "HEAD");
            }
        }
        if (fallback) {
            selected = utility::move(fallback);
            parameters = utility::move(fallback_params);
            return {};
        }
        if (allowed.empty()) {
            return response{http_code::not_found};
        }
        core::text::string allow;
        for (const auto &method: allowed) {
            if (!allow.empty()) {
                allow += ", ";
            }
            allow += method;
        }
        response reply{http_code::method_not_allowed};
        reply.header("Allow", view(allow));
        return reply;
    }
}

namespace rainy::networking::http {

    struct server::state {
        explicit state(server_options configuration) : options(utility::move(configuration)) {
        }

        const server_options options;
        mutable foundation::concurrency::mutex mutex;
        implements::route_table routes;
        implements::filters global;
        std::error_code error;
        core::memory::nebula_ptr<implements::server_backend> backend;
    };

    server::server(server_options options) : state_(core::memory::make_shared<state>(utility::move(options))) {
    }

    server::~server() {
        stop();
    }
    server::server(server &&right) noexcept = default;
    server &server::operator=(server &&right) noexcept {
        if (this != &right) {
            stop();
            state_ = utility::move(right.state_);
        }
        return *this;
    }

    server &server::route(const core::text::string_view method, const core::text::string_view pattern, handler_type handler) {
        if (state_ && handler) {
            foundation::concurrency::unique_lock lock(state_->mutex);
            auto entry =
                core::memory::make_shared<implements::route_entry>(implements::route_entry{core::text::string(method),
                                                                                           core::text::string(pattern),
                                                                                           utility::move(handler),
                                                                                           implements::classify_route(pattern),
                                                                                           {}}); // NOLINT
            for (auto &registered: state_->routes) {
                if (implements::view(registered->method) == method && implements::view(registered->pattern) == pattern) {
                    registered = utility::move(entry);
                    return *this;
                }
            }
            state_->routes.emplace_back(utility::move(entry));
        }
        return *this;
    }

    server &server::get(const core::text::string_view pattern, handler_type handler) {
        return route("GET", pattern, utility::move(handler));
    }

    server &server::head(const core::text::string_view pattern, handler_type handler) {
        return route("HEAD", pattern, utility::move(handler));
    }

    server &server::post(const core::text::string_view pattern, handler_type handler) {
        return route("POST", pattern, utility::move(handler));
    }

    server &server::put(const core::text::string_view pattern, handler_type handler) {
        return route("PUT", pattern, utility::move(handler));
    }

    server &server::patch(const core::text::string_view pattern, handler_type handler) {
        return route("PATCH", pattern, utility::move(handler));
    }

    server &server::delete_(const core::text::string_view pattern, handler_type handler) {
        return route("DELETE", pattern, utility::move(handler));
    }

    server &server::options(const core::text::string_view pattern, handler_type handler) {
        return route("OPTIONS", pattern, utility::move(handler));
    }

    std::error_code server::listen_and_serve(const address &endpoint) {
        const auto error = bind(endpoint);
        return error ? error : serve();
    }

    std::error_code server::bind(const address &bind) {
        if (!state_) {
            return std::make_error_code(std::errc::not_connected);
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        if (!state_->backend) {
            state_->backend = implements::protocols().make_server(state_->options, state_->error);
        }
        return state_->backend ? state_->backend->bind(bind) : state_->error;
    }

    address server::local_address() const noexcept {
        if (!state_) {
            return {};
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        return state_->backend ? state_->backend->local_address() : address{};
    }

    rain_fn server::http2_snapshot() const noexcept -> http2_statistics {
        if (!state_) {
            return {};
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        return state_->backend ? state_->backend->http2_snapshot() : http2_statistics{};
    }

    rain_fn server::use(middleware filter) -> server & {
        if (filter) {
            foundation::concurrency::unique_lock lock(state_->mutex);
            state_->global.emplace_back(core::memory::make_shared<middleware>(utility::move(filter)));
        }
        return *this;
    }

    rain_fn server::group(core::text::string_view prefix, functional::move_only_delegate<void(server &)> configure) -> server & {
        server nested;
        configure(nested);
        while (!prefix.empty() && prefix.back() == '/') {
            prefix = prefix.substr(0, prefix.size() - 1);
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        for (auto &entry: nested.state_->routes) {
            core::text::string full(prefix);
            if (!entry->pattern.empty() && entry->pattern.front() != '/') {
                full += "/";
            }
            full += entry->pattern;
            entry->pattern = utility::move(full);
            entry->kind = implements::classify_route(implements::view(entry->pattern));
            implements::filters chain = nested.state_->global;
            for (const auto &local: entry->local) {
                chain.emplace_back(local);
            }
            entry->local = utility::move(chain);
            bool replaced = false;
            for (auto &old: state_->routes) {
                if (old->pattern == entry->pattern && old->method == entry->method) {
                    old = entry;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                state_->routes.emplace_back(entry);
            }
        }
        return *this;
    }

#if RAINY_HAS_CXX20
    rain_fn server::async_route(core::text::string_view method, core::text::string_view pattern, async_handler handler) -> server & {
        auto shared = core::memory::make_shared<async_handler>(utility::move(handler));
        return route(method, pattern, [shared](const request &message) {
            request input(message);
            if (message.body_stream_) {
                // Preserve any materialized body read by middleware.
                input.body_ = message.body_;
            }
            auto pending = implements::invoke_route(shared, utility::move(input)).as_promise();
            while (pending.is_pending()) {
                if (implements::reactor::active()) {
                    const auto completed = implements::reactor::suspend_until(
                        &pending, [](void *value) { return !static_cast<decltype(pending) *>(value)->is_pending(); });
                    if (!completed) {
                        implements::late_routes.emplace_back(utility::move(pending));
                        return response{http_code::service_unavailable};
                    }
                } else if (!foundation::coroutine::flush()) {
                    foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
                }
            }
            return pending.get();
        });
    }

    rain_fn server::async_serve() -> foundation::coroutine::promise<std::error_code> {
        auto [pending, resolve, reject] = foundation::coroutine::promise<std::error_code>::make();
        foundation::concurrency::thread([shared = state_, resolve, reject] {
            try {
                resolve(serve_state(shared));
            } catch (...) {
                reject(std::current_exception());
            }
        }).detach();
        return pending;
    }
#endif

    std::error_code server::serve() {
        return serve_state(state_);
    }

    rain_fn server::serve_state(core::memory::shared_ptr<state> state_) -> std::error_code {
        if (!state_) {
            return std::make_error_code(std::errc::not_connected);
        }
        implements::route_table snapshot;
        implements::filters global;
        implements::server_backend *backend;
        {
            foundation::concurrency::unique_lock lock(state_->mutex);
            if (!state_->backend && !state_->error && state_->options.protocol == protocol_policy::http_3_only) {
                state_->backend = implements::protocols().make_server(state_->options, state_->error);
            }
            backend = state_->backend.get();
            if (!backend) {
                return state_->error ? state_->error : std::make_error_code(std::errc::not_connected);
            }
            snapshot = state_->routes;
            global = state_->global;
        }
        return backend->serve(
            [routes = utility::move(snapshot), global = utility::move(global), options = state_->options](request &message) {
                implements::route_ptr selected;
                auto fallback = implements::dispatch_request(routes, message, message.path_params_, selected);
                const auto invoke = [&](auto &self, std::size_t index) -> response {
                    if (index >= global.size() && (!selected || index - global.size() >= selected->local.size())) {
                        return selected ? selected->handler(message) : fallback;
                    }
                    const auto &filter = index < global.size() ? global[index] : selected->local[index - global.size()];
                    next_handler next = [&] { return self(self, index + 1); };
                    return (*filter)(message, next);
                };
                try {
                    response reply = invoke(invoke, 0);
#if RAINY_HAS_COMPRESSION
                    if (options.enable_compression && implements::apply_server_compression(options, message, reply)) {
                        return response{http_code::internal_server_error};
                    }
#endif
                    return reply;
                } catch (...) {
                    return response{http_code::internal_server_error};
                }
            });
    }

    void server::stop() noexcept {
        if (state_) {
            foundation::concurrency::unique_lock lock(state_->mutex);
            if (state_->backend) {
                state_->backend->stop();
            }
        }
    }
}
