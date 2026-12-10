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
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>

namespace rainy::networking::http::http2 {
    static bool serve_connection(foundation::io::net::implements::deadline_stream &wire,
                                 core::memory::shared_ptr<implements::request_dispatch> handler, const server_options &options,
                                 const core::concurrency::atomic<bool> &shutdown, bool preface_received) {
        auto session = core::memory::make_shared<connection>(false, options.max_request_header_size, options.max_request_body_size,
                                                             options.request_timeout, preface_received, false, options.max_response_body_size);
        core::collections::vector<foundation::concurrency::thread> workers;
        constexpr std::size_t worker_count = 8;
        workers.reserve(worker_count);
        try {
            for (std::size_t i = 0; i != worker_count; ++i) {
                workers.emplace_back([session, handler] { session->dispatch(*handler); });
            }
        } catch (...) {
            session->stop();
        }
        const auto error = session->run(wire, &shutdown, options.shutdown_timeout);
        for (auto &worker: workers) {
            worker.join();
        }
        return !error;
    }

    core::memory::nebula_ptr<implements::server_backend> make_server_backend(server_options options, std::error_code &error) {
        return http1::make_server_backend(utility::move(options), error, serve_connection);
    }
}
