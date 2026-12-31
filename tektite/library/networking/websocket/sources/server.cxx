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
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/websocket/implements/connection.hpp>
#include <rainy/networking/websocket/implements/h2_transport.hpp>
#include <rainy/networking/websocket/server.hpp>

namespace rainy::networking::websocket {
    namespace {
        using foundation::io::net::implements::after;
        using foundation::io::net::ssl::context;

        constexpr std::size_t worker_count = 8;
        constexpr std::size_t queue_limit = 64;
        constexpr auto accept_interval = std::chrono::milliseconds{20};

        std::error_code tls_failure() noexcept {
            using foundation::io::net::implements::make_error_code;
            using foundation::io::net::implements::transport_error;
            return make_error_code(transport_error::tls_failure);
        }
    }

    struct server::connection::state {
        explicit state(const server_options &options) : session{false, options.idle_timeout, options.max_message_size} {
        }

        implements::session session;
        http::request request;
    };

    struct server::state {
        using connection_ptr = core::memory::shared_ptr<connection::state>;

        struct run {
            run(const server_options &configuration, context *security, handler_type callback) :
                options{configuration}, tls{security}, handler{utility::move(callback)} {
                active.reserve(worker_count);
                queue.reserve(queue_limit);
            }

            void stop() noexcept {
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    if (!stopping.load()) {
                        shutdown_limit = after(options.shutdown_timeout);
                        stopping.store(true);
                    }
                }
                ready.notify_all();
            }

            void dispatch(connection::state &peer) {
                auto &session = peer.session;
                session.attach_stop(stopping, shutdown_limit);
                session.wire.set_deadline(after(options.idle_timeout));
                std::error_code error;
                if (tls) {
                    error = session.wire.handshake(*tls, {}, false, {});
                }
                if (!error && tls) {
                    const auto protocol = session.wire.negotiated_protocol();
                    if (protocol == "h2" && options.transport != transport_policy::http_1_1) {
                        serve_h2(session.wire);
                        return;
                    }
                    if (options.transport == transport_policy::http_2 || (!protocol.empty() && protocol != "http/1.1")) {
                        error = std::make_error_code(std::errc::protocol_not_supported);
                    }
                }
                if (!error) {
                    bool compression = false;
                    error = implements::accept_upgrade(session.wire, options.subprotocols, peer.request, session.selected,
                                                       options.enable_permessage_deflate, &compression);
                    if (!error) {
                        session.set_permessage_deflate(compression);
                    }
                }
                if (!error) {
                    session.mark_upgraded();
                }
                if (error) {
                    session.discard();
                }
                invoke(peer, error);
            }

            void invoke(connection::state &peer, std::error_code error) {
                auto &session = peer.session;
                connection handle(peer);
                try {
                    handler(error, handle);
                } catch (...) {
                    if (handle.is_open()) {
                        static_cast<void>(handle.close(close_code::internal_error));
                    }
                }
                if (handle.is_open()) {
                    if (stopping.load()) {
                        session.request_shutdown(shutdown_limit);
                    } else {
                        static_cast<void>(handle.close());
                    }
                }
            }

            void serve_h2(http::http1::connection &wire) {
                http::http2::connection multiplex(false, 65536, options.max_message_size, options.idle_timeout, false, true);
                multiplex.accept_connect([&](http::http2::stream_channel &stream) {
                    connection::state peer(options);
                    bool compression = false;
                    if (!implements::accept_h2_upgrade(stream, options.subprotocols, peer.session.selected,
                                                       options.enable_permessage_deflate, &compression)) {
                        return;
                    }
                    implements::h2_transport channel(stream);
                    peer.request = stream.upgrade_request();
                    peer.session.set_permessage_deflate(compression);
                    peer.session.mark_upgraded(channel);
                    peer.session.attach_stop(stopping, shutdown_limit);
                    {
                        foundation::concurrency::unique_lock lock(mutex);
                        h2_active.push_back(&peer.session);
                    }
                    try {
                        invoke(peer, {});
                    } catch (...) {
                        peer.session.discard();
                    }
                    {
                        foundation::concurrency::unique_lock lock(mutex);
                        const auto entry = core::algorithm::find(h2_active.begin(), h2_active.end(), &peer.session);
                        h2_active.erase(entry);
                    }
                });

                const http::implements::request_dispatch ordinary = [](const http::request &) {
                    return http::response{http::http_code::not_found};
                };
                core::collections::vector<foundation::concurrency::thread> dispatchers;
                dispatchers.reserve(worker_count);
                try {
                    for (std::size_t i = 0; i < worker_count; ++i) {
                        dispatchers.emplace_back([&] { multiplex.dispatch(ordinary); });
                    }
                } catch (...) {
                    multiplex.stop();
                }
                const core::concurrency::atomic<bool> no_cancel{false};
                wire.set_cancel_flag(no_cancel);
                const auto error = multiplex.run(wire, &stopping, options.shutdown_timeout);
                wire.set_cancel_flag(stopping);
                if (error) {
                    wire.interrupt();
                }
                for (auto &dispatcher: dispatchers) {
                    dispatcher.join();
                }
            }

            void work() noexcept {
                while (true) {
                    connection_ptr peer;
                    {
                        foundation::concurrency::unique_lock lock(mutex);
                        ready.wait(lock, [&] { return stopping.load() || !queue.empty(); });
                        if (stopping.load()) {
                            break;
                        }
                        peer = utility::move(queue.front());
                        queue.erase(queue.begin());
                        active.push_back(peer);
                    }
                    try {
                        dispatch(*peer);
                    } catch (...) {
                        peer->session.discard();
                    }
                    {
                        foundation::concurrency::unique_lock lock(mutex);
                        const auto position = core::algorithm::find_if(active.begin(), active.end(),
                                                                       [&](const auto &entry) { return entry.get() == peer.get(); });
                        active.erase(position);
                    }
                }
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    --workers;
                }
                ready.notify_all();
            }

            void enqueue(connection_ptr peer) {
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    if (stopping.load() || queue.size() == queue_limit) {
                        return;
                    }
                    queue.push_back(utility::move(peer));
                }
                ready.notify_one();
            }

            void drain() {
                connection_ptr snapshot[worker_count];
                std::size_t count = 0;
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    queue.clear();
                    for (auto *session: h2_active) {
                        try {
                            session->request_shutdown(shutdown_limit);
                        } catch (...) {
                            session->interrupt();
                        }
                    }
                    for (const auto &peer: active) {
                        snapshot[count++] = peer;
                    }
                }
                for (std::size_t i = 0; i < count; ++i) {
                    try {
                        snapshot[i]->session.request_shutdown(shutdown_limit);
                    } catch (...) {
                        snapshot[i]->session.interrupt();
                    }
                }
                foundation::concurrency::unique_lock lock(mutex);
                if (!ready.wait_until(lock, shutdown_limit, [&] { return workers == 0; })) {
                    for (auto *session: h2_active) {
                        session->interrupt();
                    }
                    for (const auto &peer: active) {
                        peer->session.interrupt();
                    }
                }
            }

            const server_options &options;
            context *const tls;
            handler_type handler;
            foundation::concurrency::mutex mutex;
            foundation::concurrency::condition_variable ready;
            core::collections::vector<connection_ptr> queue;
            core::collections::vector<connection_ptr> active;
            core::collections::vector<implements::session *> h2_active;
            core::concurrency::atomic<bool> stopping{false};
            implements::deadline shutdown_limit{};
            std::size_t workers{};
        };

        explicit state(server_options configuration) : options{utility::move(configuration)} {
        }

        const server_options options;
        mutable foundation::concurrency::mutex mutex;
        foundation::io::net::implements::deadline_listener listener;
        core::memory::nebula_ptr<context> tls;
        address bound;
        core::memory::shared_ptr<run> current;
    };

    server::connection::connection(state &value) noexcept : state_{&value} {
    }

    result server::connection::send(message_type type, core::text::string_view payload) {
        return state_->session.send(type, payload);
    }

    result server::connection::receive(message &out) {
        return state_->session.receive(out);
    }

    result server::connection::ping(core::text::string_view payload) {
        return state_->session.ping(payload);
    }

    result server::connection::close(close_code code, core::text::string_view reason) {
        return state_->session.close(code, reason);
    }

    bool server::connection::is_open() const noexcept {
        return state_->session.is_open();
    }

    core::text::string_view server::connection::subprotocol() const noexcept {
        return state_->session.selected;
    }

    transport_policy server::connection::negotiated_transport() const noexcept {
        return state_->session.negotiated_transport();
    }

    core::text::string_view server::connection::path() const noexcept {
        return state_->request.target().path();
    }

    core::text::string_view server::connection::query() const noexcept {
        return state_->request.target().query();
    }

    core::text::string_view server::connection::header(core::text::string_view name) const noexcept {
        return state_->request.header(name);
    }

    server::server(server_options options) : state_{core::memory::make_nebula<state>(utility::move(options))} {
    }
    server::~server() = default;
    server::server(server &&right) noexcept = default;
    server &server::operator=(server &&right) noexcept = default;

    std::error_code server::bind() {
        if (!state_) {
            return std::make_error_code(std::errc::not_connected);
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        if (state_->listener.is_open() || state_->current) {
            return std::make_error_code(std::errc::address_in_use);
        }
        if (!implements::valid_protocols(state_->options.subprotocols)) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        if (!state_->options.tls && state_->options.transport == transport_policy::http_2) {
            return std::make_error_code(std::errc::protocol_not_supported);
        }
        core::memory::nebula_ptr<context> tls;
        if (state_->options.tls) {
#if RAINY_HAS_OPENSSL
            try {
                tls = core::memory::make_nebula<context>(foundation::io::net::ssl::method::tls_server);
                if (const auto error = implements::configure_server_tls(*tls, *state_->options.tls, state_->options.transport)) {
                    return error;
                }
            } catch (const std::system_error &) {
                return tls_failure();
            }
#else
            return tls_failure();
#endif
        }
        foundation::io::net::implements::transport_address actual;
        if (const auto error = state_->listener.bind({state_->options.host, state_->options.port}, actual)) {
            return error;
        }
        state_->tls = utility::move(tls);
        state_->bound = {utility::move(actual.host), actual.port};
        return {};
    }

    address server::local_address() const noexcept {
        if (!state_) {
            return {};
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        return state_->bound;
    }

    std::error_code server::listen_and_serve(handler_type handler) {
        if (const auto error = bind()) {
            return error;
        }
        return serve(utility::move(handler));
    }

    std::error_code server::serve(handler_type handler) {
        if (!state_) {
            return std::make_error_code(std::errc::not_connected);
        }
        if (!handler) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        core::memory::shared_ptr<state::run> run;
        {
            foundation::concurrency::unique_lock lock(state_->mutex);
            if (state_->current) {
                return std::make_error_code(std::errc::operation_in_progress);
            }
            if (!state_->listener.is_open()) {
                return std::make_error_code(std::errc::not_connected);
            }
            run = core::memory::make_shared<state::run>(state_->options, state_->tls.get(), utility::move(handler));
            state_->current = run;
        }

        core::collections::vector<foundation::concurrency::thread> workers;
        std::error_code error;
        try {
            workers.reserve(worker_count);
            for (std::size_t i = 0; i < worker_count; ++i) {
                foundation::concurrency::unique_lock lock(run->mutex);
                if (run->stopping.load()) {
                    break;
                }
                workers.emplace_back([run] { run->work(); });
                ++run->workers;
            }
            while (!run->stopping.load()) {
                auto peer = core::memory::make_shared<connection::state>(state_->options);
                error = state_->listener.accept(peer->session.wire, run->stopping, after(accept_interval));
                if (error == std::errc::timed_out) {
                    error.clear();
                    continue;
                }
                if (error) {
                    break;
                }
                run->enqueue(utility::move(peer));
            }
        } catch (const std::system_error &failure) {
            error = failure.code();
        } catch (...) {
            error = std::make_error_code(std::errc::not_enough_memory);
        }

        const bool stopped = run->stopping.load();
        run->stop();
        {
            foundation::concurrency::unique_lock lock(state_->mutex);
            state_->listener.close();
            state_->bound = {};
        }
        run->drain();
        for (auto &worker: workers) {
            worker.join();
        }
        {
            foundation::concurrency::unique_lock lock(state_->mutex);
            state_->current.reset();
        }
        return stopped && error == std::errc::operation_canceled ? std::error_code{} : error;
    }

    void server::stop() noexcept {
        if (!state_) {
            return;
        }
        foundation::concurrency::unique_lock lock(state_->mutex);
        if (state_->current) {
            state_->current->stop();
        } else {
            state_->listener.close();
            state_->bound = {};
        }
    }
}
