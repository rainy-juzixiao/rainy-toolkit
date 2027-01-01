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
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/implements/http2/statistics.hpp>
#include <rainy/networking/http/implements/reactor.hpp>

namespace rainy::networking::http::http2 {
    namespace {
        class statistics_backend final : public implements::server_backend {
        public:
            statistics_backend(core::memory::nebula_ptr<implements::server_backend> inner,
                               core::memory::shared_ptr<statistics> counters) :
                counters_(utility::move(counters)), inner_(utility::move(inner)) {
            }

            rain_fn bind(const address &requested) -> std::error_code override {
                return inner_->bind(requested);
            }

            rain_fn local_address() const noexcept -> address override {
                return inner_->local_address();
            }

            rain_fn serve(implements::request_dispatch dispatch) -> std::error_code override {
                return inner_->serve(utility::move(dispatch));
            }

            rain_fn stop() noexcept -> void override {
                inner_->stop();
            }

            rain_fn http2_snapshot() const noexcept -> http2_statistics override {
                return counters_->snapshot();
            }

        private:
            core::memory::shared_ptr<statistics> counters_;
            core::memory::nebula_ptr<implements::server_backend> inner_;
        };
    }

    static rain_fn serve_connection(foundation::io::net::implements::deadline_stream &wire,
                                    core::memory::shared_ptr<implements::request_dispatch> handler, const server_options &options,
                                    const core::concurrency::atomic<bool> &shutdown, bool preface_received, void *context) -> bool {
        auto *counters = static_cast<statistics *>(context);
        auto session = core::memory::make_shared<connection>(false, options.max_request_header_size, options.max_request_body_size,
                                                             options.request_timeout, preface_received, false,
                                                             options.max_response_body_size, options.http2, counters);
        constexpr std::size_t worker_count = 8;
        implements::route_worker workers[worker_count];
        std::size_t started = 0;
        try {
            for (std::size_t i = 0; i != worker_count; ++i) {
                workers[i].start([session, handler] {
                    try {
                        session->dispatch(*handler);
                    } catch (...) {
                        session->stop();
                    }
                });
                ++started;
            }
        } catch (...) {
            session->stop();
        }
        const auto error = session->run(wire, &shutdown, options.shutdown_timeout);
        for (std::size_t i = 0; i < started; ++i) {
            workers[i].join();
        }
        return !error;
    }

    rain_fn make_server_backend(server_options options, std::error_code &error)
        -> core::memory::nebula_ptr<implements::server_backend> {
        error.clear();
        if (!validate_options(options.http2)) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        auto counters = core::memory::make_shared<statistics>();
        auto inner = http1::make_server_backend(utility::move(options), error, serve_connection, counters.get());
        if (!inner) {
            return {};
        }
        return core::memory::make_nebula<statistics_backend>(utility::move(inner), utility::move(counters));
    }
}
