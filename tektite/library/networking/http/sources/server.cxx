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
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/server.hpp>

namespace rainy::networking::http {
    namespace {

        struct route_entry {
            core::text::string method;
            core::text::string pattern;
            server::handler_type handler;
            bool parameterized;
        };

        using route_ptr = core::memory::shared_ptr<route_entry>;
        using route_table = core::collections::vector<route_ptr>;

        core::text::string_view view(const core::text::string &text) noexcept {
            return {text.data(), text.size()};
        }

        bool is_parameter(const core::text::string_view part) noexcept {
            return part.size() > 2 && part.front() == '{' && part.back() == '}';
        }

        bool has_parameter(core::text::string_view pattern) {
            for (;;) {
                const auto slash = pattern.find('/');
                if (is_parameter(pattern.substr(0, slash))) {
                    return true;
                }
                if (slash == core::text::string_view::npos) {
                    return false;
                }
                pattern = pattern.substr(slash + 1);
            }
        }

        bool match_path(core::text::string_view pattern, core::text::string_view path, header_fields &parameters) {
            for (;;) {
                const auto next_pattern = pattern.find('/');
                const auto next_path = path.find('/');
                const auto part = pattern.substr(0, next_pattern);
                const auto value = path.substr(0, next_path);
                if (is_parameter(part)) {
                    if (value.empty()) {
                        return false;
                    }
                    parameters.push_back({core::text::string(part.substr(1, part.size() - 2)), core::text::string(value)}); // NOLINT
                } else if (part != value) {
                    return false;
                }
                if (next_pattern == core::text::string_view::npos || next_path == core::text::string_view::npos) {
                    return next_pattern == next_path;
                }
                pattern = pattern.substr(next_pattern + 1);
                path = path.substr(next_path + 1);
            }
        }

        void remember_method(core::collections::vector<core::text::string> &methods, const core::text::string &method) {
            for (const auto &existing: methods) {
                if (existing == method) {
                    return;
                }
            }
            methods.emplace_back(method);
        }

        response dispatch_request(const route_table &routes, const request &message, header_fields &parameters, route_ptr &selected) {
            const auto path = view(message.target().path());
            const bool exact = core::algorithm::any_of(routes.begin(), routes.end(), [&](const auto &entry) {
                return !entry->parameterized && view(entry->pattern) == path;
            });

            route_ptr fallback;
            header_fields fallback_params;
            core::collections::vector<core::text::string> allowed;
            for (const auto &entry: routes) {
                header_fields matched_params;
                if (exact ? entry->parameterized || view(entry->pattern) != path
                          : !match_path(view(entry->pattern), path, matched_params)) {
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

    struct server::state {
        explicit state(server_options configuration) : options(utility::move(configuration)) {
        }

        const server_options options;
        mutable foundation::concurrency::mutex mutex;
        route_table routes;
        std::error_code error;
        core::memory::nebula_ptr<implements::server_backend> backend;
    };

    server::server(server_options options) : state_(core::memory::make_nebula<state>(utility::move(options))) {
    }

    server::~server() = default;
    server::server(server &&right) noexcept = default;
    server &server::operator=(server &&right) noexcept = default;

    server &server::route(const core::text::string_view method, const core::text::string_view pattern, handler_type handler) {
        if (state_ && handler) {
            foundation::concurrency::unique_lock lock(state_->mutex);
            auto entry = core::memory::make_shared<route_entry>(
                route_entry{core::text::string(method), core::text::string(pattern), utility::move(handler), has_parameter(pattern)}); // NOLINT
            for (auto &registered: state_->routes) {
                if (view(registered->method) == method && view(registered->pattern) == pattern) {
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

    std::error_code server::serve() {
        if (!state_) {
            return std::make_error_code(std::errc::not_connected);
        }
        route_table snapshot;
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
        }
        return backend->serve([routes = utility::move(snapshot)](request &message) {
            route_ptr selected;
            auto fallback = dispatch_request(routes, message, message.path_params_, selected);
            return selected ? selected->handler(message) : fallback;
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
