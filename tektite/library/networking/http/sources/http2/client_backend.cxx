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
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/implements/http2/statistics.hpp>
#include <rainy/networking/http/implements/proxy_env.hpp>
#include <rainy/networking/http/implements/reactor.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::http2 {
    namespace {
        struct connection_driver {
            connection_driver(core::memory::nebula_ptr<http1::connection> socket, const client_options &options,
                              core::memory::shared_ptr<statistics> counters) :
                wire(utility::move(socket)), stats(utility::move(counters)),
                session(true, 65536, options.max_response_body_size, options.timeout, false, false, 0, options.http2, stats.get()) {
                worker.start([this] {
                    // The connection outlives the request that dialled it and
                    // can subsequently serve both sync and async streams.
                    try {
                        implements::reactor loop;
                        loop.start([this] { session.run(*wire); });
                        while (!loop.empty()) {
                            loop.advance();
                        }
                    } catch (const std::system_error &failure) {
                        session.fail_start(failure.code());
                    } catch (...) {
                        session.fail_start(std::make_error_code(std::errc::not_enough_memory));
                    }
                    wire->close();
                });
            }

            ~connection_driver() {
                if (worker.joinable()) {
                    session.stop();
                    worker.join();
                }
            }

            core::memory::nebula_ptr<http1::connection> wire;
            core::memory::shared_ptr<statistics> stats;
            connection session;
            foundation::concurrency::thread worker;
        };

        struct endpoint {
            explicit endpoint(const request_target &target) :
                scheme(target.scheme()), host(target.host()),
                port(target.port() ? *target.port() : static_cast<std::uint16_t>(scheme == "https" ? 443 : 80)) {
            }

            bool matches(const request_target &target) const {
                return scheme == target.scheme() && implements::ascii_iequals(host, target.host()) &&
                       port == (target.port() ? *target.port() : (scheme == "https" ? 443 : 80));
            }

            const core::text::string scheme;
            const core::text::string host;
            const std::uint16_t port;
            foundation::concurrency::mutex mutex;
            foundation::concurrency::condition_variable changed;
            core::memory::shared_ptr<connection_driver> driver;
            bool connecting{false};
            bool use_http1{false};
        };

        class client_backend final : public implements::client_backend {
        public:
            client_backend(client_options options, implements::proxy_routes routes) :
                options_(utility::move(options)), proxies_(utility::move(routes)),
                http1_(http1::make_client_backend(http1_options(options_), proxies_)),
                statistics_(core::memory::make_shared<statistics>()) {
            }

            result send(const request &message, const implements::deadline limit) override {
                return send_body(message, nullptr, limit);
            }

            result send(const request &message, implements::select_body_sink &select, implements::deadline limit) override {
                return send_body(message, &select, limit);
            }

            result send_body(const request &message, implements::select_body_sink *select, const implements::deadline limit) {
                if (std::chrono::steady_clock::now() >= limit) {
                    return std::make_error_code(std::errc::timed_out);
                }
                const auto &target = message.target();
                if (target.host().empty() || (target.port() && *target.port() == 0) ||
                    (target.scheme() != "https" && target.scheme() != "http")) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
                const bool forced = options_.protocol == protocol_policy::http_2_only || message.version() == http_version::http_2;
                if (!forced && (target.scheme() == "http" || message.version() == http_version::http_1_0)) {
                    return send_http1(message, select, limit);
                }
                const auto origin = endpoint_for(target);
                bool fallback = false;
                std::error_code error;
                const auto driver = connection_for(*origin, target, forced, limit, fallback, error);
                if (error) {
                    return error;
                }
                if (fallback) {
                    return send_http1(message, select, limit);
                }
                version_.store(http_version::http_2);
                return select ? driver->session.send(message, *select, limit) : driver->session.send(message, limit);
            }

            void close_idle() noexcept override {
                try {
                    core::collections::vector<core::memory::shared_ptr<connection_driver>> closed;
                    foundation::concurrency::unique_lock registry_lock(mutex_);
                    for (const auto &origin: endpoints_) {
                        foundation::concurrency::unique_lock entry_lock(origin->mutex);
                        if (origin->driver && origin->driver->session.close_if_idle()) {
                            closed.push_back(utility::move(origin->driver));
                        }
                        origin->use_http1 = false;
                    }
                } catch (...) {
                }
                http1_->close_idle();
            }

            http_version negotiated_version() const noexcept override {
                return version_.load();
            }

            rain_fn http2_snapshot() const noexcept -> http2_statistics override {
                return statistics_->snapshot();
            }

        private:
            static client_options http1_options(client_options options) {
                options.protocol = protocol_policy::http_1_1_only;
                return options;
            }

            result send_http1(const request &message, implements::select_body_sink *select, const implements::deadline limit) {
                auto result = select ? http1_->send(message, *select, limit) : http1_->send(message, limit);
                if (result) {
                    version_.store(result->version());
                }
                return result;
            }

            core::memory::shared_ptr<endpoint> endpoint_for(const request_target &target) {
                foundation::concurrency::unique_lock lock(mutex_);
                for (const auto &entry: endpoints_) {
                    if (entry->matches(target)) {
                        return entry;
                    }
                }
                auto entry = core::memory::make_shared<endpoint>(target);
                endpoints_.push_back(entry);
                return entry;
            }

            rain_fn dial(const endpoint &origin, const request_target &target, const bool forced, const implements::deadline limit,
                         bool &fallback, std::error_code &error) -> core::memory::shared_ptr<connection_driver> {
                const auto *proxy = proxies_.select(origin.scheme, origin.host, origin.port);
                if (proxy && origin.scheme != "https") {
                    error = std::make_error_code(std::errc::protocol_not_supported);
                    return {};
                }
                auto wire = core::memory::make_nebula<http1::connection>();
                wire->set_deadline(limit);
                error = proxy ? implements::connect_proxy(*wire, *proxy, origin.host, origin.port, true)
                              : wire->connect(origin.host, origin.port);
                if (error) {
                    return {};
                }
                if (origin.scheme == "https") {
#if RAINY_HAS_OPENSSL
                    foundation::io::net::ssl::context context(foundation::io::net::ssl::method::tls_client);
                    if ((error = http1::configure_tls(context, options_.tls))) {
                        return {};
                    }
                    if (forced) {
                        context.set_alpn_protos({"h2"});
                    } else {
                        context.set_alpn_protos({"h2", "http/1.1"});
                    }
                    if ((error = wire->handshake(context, options_.tls.server_name.empty() ? origin.host : options_.tls.server_name,
                                                 options_.tls.verify_hostname, {}))) {
                        return {};
                    }
                    if (const auto protocol = wire->negotiated_protocol(); protocol != "h2") {
                        if (forced || (!protocol.empty() && protocol != "http/1.1")) {
                            error = std::make_error_code(std::errc::protocol_not_supported);
                            return {};
                        }
                        http1::seed_client_connection(*http1_, target, utility::move(wire));
                        fallback = true;
                        return {};
                    }
#else
                    static_cast<void>(target);
                    static_cast<void>(forced);
                    static_cast<void>(fallback);
                    error = foundation::io::net::implements::make_error_code(
                        foundation::io::net::implements::transport_error::tls_failure);
                    return {};
#endif
                }
                return core::memory::make_shared<connection_driver>(utility::move(wire), options_, statistics_);
            }

            rain_fn connection_for(endpoint &origin, const request_target &target, const bool forced, const implements::deadline limit,
                                   bool &fallback, std::error_code &error) -> core::memory::shared_ptr<connection_driver> {
                {
                    foundation::concurrency::unique_lock lock(origin.mutex);
                    const auto ready = [&] { return !origin.connecting; };
                    if (!implements::wait_ready(lock, origin.changed, limit, ready)) {
                        error = std::make_error_code(std::errc::timed_out);
                        return {};
                    }
                    if (origin.driver && origin.driver->session.can_accept()) {
                        return origin.driver;
                    }
                    if (origin.driver && !origin.driver->session.closed()) {
                        error = std::make_error_code(std::errc::connection_aborted);
                        return {};
                    }
                    core::memory::shared_ptr<connection_driver> retired = utility::move(origin.driver);
                    if (!forced && origin.use_http1) {
                        fallback = true;
                        return {};
                    }
                    origin.connecting = true;
                }

                core::memory::shared_ptr<connection_driver> driver;
                try {
                    driver = dial(origin, target, forced, limit, fallback, error);
                } catch (const std::system_error &exception) {
                    error = exception.code();
                } catch (...) {
                    error = std::make_error_code(std::errc::io_error);
                }

                {
                    foundation::concurrency::unique_lock lock(origin.mutex);
                    origin.driver = driver;
                    origin.use_http1 = fallback;
                    origin.connecting = false;
                }
                origin.changed.notify_all();
                return driver;
            }

            const client_options options_;
            const implements::proxy_routes proxies_;
            core::memory::nebula_ptr<implements::client_backend> http1_;
            core::memory::shared_ptr<statistics> statistics_;
            foundation::concurrency::mutex mutex_;
            core::collections::vector<core::memory::shared_ptr<endpoint>> endpoints_;
            core::concurrency::atomic<http_version> version_{http_version::http_1_1};
        };
    }

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(client_options options, implements::proxy_routes routes) {
        return core::memory::make_nebula<client_backend>(utility::move(options), utility::move(routes));
    }
}
