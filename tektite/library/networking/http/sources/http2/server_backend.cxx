#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>

namespace rainy::networking::http::http2 {
    static void serve_connection(foundation::io::net::implements::deadline_stream &wire,
                                 core::memory::shared_ptr<implements::request_dispatch> handler, const server_options &options,
                                 const core::concurrency::atomic<bool> &shutdown, bool preface_received) {
        auto session = core::memory::make_shared<connection>(false, options.max_request_header_size, options.max_request_body_size,
                                                             options.request_timeout, preface_received);
        core::collections::vector<foundation::concurrency::thread> workers;
        constexpr std::size_t worker_count = 8;
        workers.reserve(worker_count);
        try {
            for (std::size_t i = 0; i != worker_count; ++i) {
                workers.emplace_back([session, handler] { session->dispatch(*handler); });
            }
        } catch (...) {
            session->stop();
            // Running the pump with an immediate stop wakes the workers already created.
        }
        session->run(wire, &shutdown, options.shutdown_timeout);
        const bool finished = session->dispatch_finished();
        for (auto &worker: workers) {
            if (finished) {
                worker.join();
            } else {
                worker.detach();
            }
        }
    }

    core::memory::nebula_ptr<implements::server_backend> make_server_backend(server_options options, std::error_code &error) {
        return http1::make_server_backend(utility::move(options), error, serve_connection);
    }
}
