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
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http1/writer.hpp>
#include <rainy/networking/http/implements/http2/frame.hpp>
#include <rainy/networking/http/implements/reactor.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::http1 {
    namespace {

        core::text::string_view view(const core::text::string &text) noexcept {
            return {text.data(), text.size()};
        }

        void reject(connection &stream, const http_code status, const http_version version) {
            std::error_code error;
            response reply{status, version};
            reply.header("Connection", "close");
            const auto wire = encode_response(reply, error);
            if (!error) {
                write_wire(stream, wire, error);
            }
        }

        response prepare_reply(response reply, const http_version version, const bool close, const bool preserve_length = false) {
            if (static_cast<unsigned int>(reply.status()) < 200 || static_cast<unsigned int>(reply.status()) > 599) {
                reply = response{http_code::internal_server_error};
            }
            if (reply.status() == http_code::no_content || reply.status() == http_code::not_modified ||
                reply.status() == http_code::reset_content) {
                reply.body({});
            }

            header_fields fields;
            for (const auto &field: reply.headers()) {
                if (const auto name = field.name.to_lower_copy();
                    (preserve_length || name != "content-length") && name != "transfer-encoding" && name != "connection" && name != "keep-alive" &&
                    name != "proxy-connection" && name != "upgrade" && name != "trailer" && name != "te" &&
                    !implements::has_connection_option(reply.headers(), view(name))) {
                    fields.push_back(field);
                }
            }
            if (close) {
                fields.push_back({"Connection", "close"}); // NOLINT
            } else if (version == http_version::http_1_0) {
                fields.push_back({"Connection", "keep-alive"}); // NOLINT
            }
            return reply.version(version).headers(utility::move(fields));
        }

        constexpr std::size_t worker_count = 8;
        constexpr std::size_t queue_limit = 64;
        constexpr std::size_t idle_limit = 128;

        struct idle_connection {
            core::memory::nebula_ptr<connection> stream;
            implements::deadline expires;
        };

        enum class connection_action {
            keep,
            close,
            abort
        };

        struct server_run {
            server_run(server_options configuration, core::memory::shared_ptr<foundation::io::net::ssl::context> tls_context,
                       implements::request_dispatch dispatcher, const multiplexed_dispatch alternative, void *alternative_context) :
                options(utility::move(configuration)), tls(utility::move(tls_context)),
                dispatch(core::memory::make_shared<implements::request_dispatch>(utility::move(dispatcher))), multiplex(alternative),
                multiplex_context(alternative_context) {
                active.reserve(worker_count * (idle_limit + 1));
                queue.reserve(queue_limit);
                idle.reserve(idle_limit);
            }

            void stop() {
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    if (!stopping.exchange(true)) {
                        shutdown_limit = foundation::io::net::implements::after(options.shutdown_timeout);
                    }
                }
                ready.notify_all();
            }

            rain_fn handle(connection &stream) const -> connection_action {
                stream.set_cancel_flag(force);
                stream.set_deadline(foundation::io::net::implements::after(options.request_timeout));
                if (tls && !stream.encrypted()) {
                    if (const auto error = stream.handshake(*tls, {}, false, {})) {
                        return connection_action::abort;
                    }
                }
                if (stopping.load()) {
                    return connection_action::close;
                }
                if (tls) {
                    const auto protocol = stream.negotiated_protocol();
                    if (protocol == "h2") {
                        return multiplex && multiplex(stream, dispatch, options, stopping, false, multiplex_context)
                                   ? connection_action::close
                                   : connection_action::abort;
                    }
                    if (options.protocol == protocol_policy::http_2_only || (!protocol.empty() && protocol != "http/1.1")) {
                        return connection_action::abort;
                    }
                } else if (options.protocol == protocol_policy::http_2_only) {
                    return multiplex(stream, dispatch, options, stopping, false, multiplex_context) ? connection_action::close
                                                                                                    : connection_action::abort;
                }
                stream.set_request_deadline(foundation::io::net::implements::after(options.idle_timeout), options.request_timeout,
                                            stopping);
                std::error_code error;
                constexpr core::text::string_view preface{http2::connection_preface};
                char prefix_bytes[preface.size()];
                core::text::string_view prefix;
                if (multiplex && !tls && !stream.cleartext_protocol_selected) {
                    stream.cleartext_protocol_selected = true;
                    std::size_t size = 0;
                    while (size < preface.size()) {
                        const auto count =
                            stream.read_some(foundation::io::mutable_buffer{prefix_bytes + size, preface.size() - size}, error);
                        if (error) {
                            return connection_action::abort;
                        }
                        size += count;
                        prefix = {prefix_bytes, size};
                        if (count == 0 || prefix != preface.substr(0, size)) {
                            break;
                        }
                    }
                    if (prefix == preface) {
                        stream.finish_waiting_for_request();
                        return multiplex(stream, dispatch, options, stopping, true, multiplex_context) ? connection_action::close
                                                                                                       : connection_action::abort;
                    }
                }
                const auto head = stream.input.head(stream, error, options.max_request_header_size, prefix);
                stream.finish_waiting_for_request();
                if (error) {
                    if (error == std::errc::not_connected ||
                        (error == std::errc::operation_canceled && stopping.load() && !force.load())) {
                        return connection_action::close;
                    }
                    if (error == std::errc::message_size) {
                        reject(stream, http_code::request_header_fields_too_large, http_version::http_1_1);
                    } else if (error == std::errc::protocol_error) {
                        reject(stream, http_code::bad_request, http_version::http_1_1);
                    }
                    return connection_action::abort;
                }
                request message;
                std::size_t length{};
                bool chunked{};
                if (!parse_request_head(view(head), message, length, chunked, error)) {
                    reject(stream, error == std::errc::protocol_not_supported ? http_code::not_implemented : http_code::bad_request,
                           http_version::http_1_1);
                    return connection_action::abort;
                }
                const auto version = message.version();
                if (message.method() == "CONNECT") {
                    reject(stream, http_code::method_not_allowed, version);
                    return connection_action::abort;
                }
                if (length > options.max_request_body_size) {
                    reject(stream, http_code::payload_too_large, version);
                    return connection_action::close;
                }
                if (const auto expect = message.header("Expect"); !expect.empty()) {
                    if (version != http_version::http_1_1 || !implements::ascii_iequals(expect, "100-continue")) {
                        reject(stream, http_code::expectation_failed, version);
                        return connection_action::abort;
                    }
                    if (chunked || length != 0) {
                        if (const core::text::string interim = "HTTP/1.1 100 Continue\r\n\r\n";
                            write_wire(stream, interim, error) != interim.size() || error) {
                            return connection_action::abort;
                        }
                    }
                }
                body_reader incoming(stream, (chunked ? response_framing::chunked : response_framing::content_length),
                                     length, options.max_request_body_size);
                struct request_body_guard {
                    core::memory::shared_ptr<implements::body_stream> state;
                    ~request_body_guard() { implements::body_access::expire(state); }
                } guard;
                if (message.method() != "HEAD" && (chunked || length != 0)) {
                    guard.state = implements::body_access::attach(message, [&](core::text::string &bytes, std::size_t maximum) {
                        return incoming.next(bytes, maximum);
                    });
                }

                if (message.target().form() != request_target_form::absolute) {
                    auto target = message.target();
                    target.scheme(stream.encrypted() ? "https" : "http");
                    message.target(utility::move(target));
                }
                response reply;
                try {
                    reply = (*dispatch)(message);
                } catch (...) {
                    reply = response{http_code::internal_server_error};
                }
                const auto body_error = implements::body_access::error(guard.state);
                if (body_error == std::errc::message_size) {
                    reject(stream, http_code::payload_too_large, version);
                    return connection_action::close;
                }
                if (body_error == std::errc::invalid_argument || body_error == std::errc::protocol_error) {
                    reject(stream, http_code::bad_request, version);
                    return connection_action::abort;
                }
                const bool head_request = message.method() == "HEAD";
                const bool streamed = reply.streaming();
                const auto status = reply.status();
                const auto number = static_cast<unsigned>(status);
                const bool send_source = streamed && number >= 200 && number <= 599 && !head_request && status != http_code::no_content &&
                                         status != http_code::not_modified && status != http_code::reset_content;
                const bool close =
                    body_error || stopping.load() || (incoming.done() && stream.input.buffered()) ||
                    (send_source && version == http_version::http_1_0) || implements::has_connection_option(message.headers(), "close") ||
                    (version == http_version::http_1_0 && !implements::has_connection_option(message.headers(), "keep-alive"));
                auto source = send_source ? implements::body_access::take(reply) : body_source{};
                reply = prepare_reply(utility::move(reply), version, close, streamed && (head_request || status == http_code::not_modified));
                if (source && version == http_version::http_1_1) {
                    reply.header("Transfer-Encoding", "chunked");
                }
                const auto wire = (source || (streamed && (head_request || status == http_code::not_modified)))
                                      ? encode_response_head(reply, view(message.method()), error)
                                      : encode_response(reply, view(message.method()), error);
                if (error) {
                    reject(stream, http_code::internal_server_error, version);
                    return connection_action::abort;
                }
                if (write_wire(stream, wire, error) != wire.size() || error) {
                    return connection_action::abort;
                }
                if (source && write_stream_body(stream, source, version == http_version::http_1_1, options.max_response_body_size)) {
                    return connection_action::abort;
                }
                if (!close && !incoming.done()) {
                    body_sink discard;
                    if (incoming.consume(discard)) {
                        return connection_action::abort;
                    }
                }
                return close ? connection_action::close : connection_action::keep;
            }

            void park(core::memory::nebula_ptr<connection> stream) {
                foundation::concurrency::unique_lock lock(mutex);
                if (!stopping.load() && idle.size() + watching < idle_limit) {
                    idle.push_back({utility::move(stream), foundation::io::net::implements::after(options.idle_timeout)}); // NOLINT
#if RAINY_USING_WINDOWS
                    if (listener_loop) {
                        listener_loop->notify();
                    }
#endif
                }
            }

            rain_fn watch_idle(idle_connection item) -> void {
                // Pipelined bytes and decrypted TLS records need no new socket event.
                const auto error =
                    item.stream->input.buffered() ? std::error_code{} : item.stream->wait_readable(item.expires, stopping);
                foundation::concurrency::unique_lock lock(mutex);
                while (!error && !stopping.load() && queue.size() >= queue_limit && std::chrono::steady_clock::now() < item.expires) {
                    lock.unlock();
                    implements::reactor::suspend();
                    lock.lock();
                }
                --watching;
                if (error || stopping.load() || std::chrono::steady_clock::now() >= item.expires) {
                    lock.unlock();
                    item.stream->abort();
                    return;
                }
                queue.push_back(utility::move(item.stream));
                lock.unlock();
                ready.notify_one();
            }

            rain_fn listen(listener &source, std::error_code &error) -> void {
                implements::reactor loop;
#if RAINY_USING_WINDOWS
                // Publish and withdraw the listener under the same lock as park().
                // The registration dies before the event, including during unwinding.
                struct registration {
                    server_run &owner;

                    ~registration() {
                        foundation::concurrency::unique_lock lock(owner.mutex);
                        owner.listener_loop = nullptr;
                    }
                } registered{*this};
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    listener_loop = &loop;
                }
#endif
                loop.start([&] {
                    try {
                        while (!stopping.load()) {
                            auto stream = source.accept(stopping, (implements::deadline::max)(), error);
                            if (error) {
                                break;
                            }
                            park(utility::move(stream));
                        }
                    } catch (const std::system_error &failure) {
                        error = failure.code();
                    } catch (...) {
                        error = std::make_error_code(std::errc::not_enough_memory);
                    }
                    stop();
                });
                // Always drain outstanding native requests before releasing their stacks.
                while (!loop.empty()) {
                    try {
                        while (!stopping.load() && !loop.full()) {
                            foundation::concurrency::unique_lock lock(mutex);
                            if (idle.empty()) {
                                break;
                            }
                            auto item = utility::move(idle.back());
                            idle.pop_back();
                            ++watching;
                            lock.unlock();
                            try {
                                loop.start([this, item = utility::move(item)]() mutable { watch_idle(utility::move(item)); },
                                           [this] { stop(); });
                            } catch (...) {
                                lock.lock();
                                --watching;
                                throw;
                            }
                        }
                    } catch (...) {
                        error = std::make_error_code(std::errc::not_enough_memory);
                        stop();
                    }
                    loop.advance();
                }
            }

            rain_fn process(core::memory::nebula_ptr<connection> stream) -> void {
                auto action = connection_action::abort;
                try {
                    action = handle(*stream);
                } catch (...) {
                }
                {
                    foundation::concurrency::unique_lock lock(mutex);
                    if (action == connection_action::abort || force.load()) {
                        stream->abort();
                        action = connection_action::abort;
                    } else if (action == connection_action::close) {
                        stream->close();
                    }
                    const auto it = core::algorithm::find(active.begin(), active.end(), stream.get());
                    active.erase(it);
                }
                if (action == connection_action::keep) {
                    try {
                        park(utility::move(stream));
                    } catch (...) {
                    }
                }
            }

            rain_fn work() -> void {
                implements::reactor loop;
                for (;;) {
                    core::memory::nebula_ptr<connection> stream;
                    {
                        foundation::concurrency::unique_lock lock(mutex);
                        const bool idle = loop.empty();
                        if (idle) {
                            ready.wait(lock, [&] { return stopping.load() || !queue.empty(); });
                            if (stopping.load()) {
                                break;
                            }
                        }

                        // A synchronous handler can block its entire reactor. Assign work to
                        // idle threads first, then multiplex when every worker owns a session.
                        if (!stopping.load() && !queue.empty() && !loop.full() && (idle || busy_workers == workers)) {
                            if (idle) {
                                ++busy_workers;
                            }
                            stream = utility::move(queue.front());
                            queue.erase(queue.begin());
                            if (!queue.empty() && busy_workers < workers) {
                                ready.notify_one();
                            }
                        }
                    }
                    if (stream) {
                        try {
                            loop.start(
                                [this, stream = utility::move(stream)]() mutable {
                                    {
                                        foundation::concurrency::unique_lock lock(mutex);
                                        active.push_back(stream.get());
                                    }
                                    process(utility::move(stream));
                                },
                                [this] { stop(); });
                        } catch (...) {
                            // Allocation failed before admission. The owning closure closes the stream.
                        }
                    } else {
                        loop.advance(force.load());
                    }

                    // Release the reservation after the last session, including a failed start.
                    if (loop.empty()) {
                        foundation::concurrency::unique_lock lock(mutex);
                        --busy_workers;
                    }
                }
            }

            const server_options options;
            const core::memory::shared_ptr<foundation::io::net::ssl::context> tls;
            const core::memory::shared_ptr<implements::request_dispatch> dispatch;
            const multiplexed_dispatch multiplex;
            void *const multiplex_context;
            foundation::concurrency::mutex mutex;
            foundation::concurrency::condition_variable ready;
            core::collections::vector<core::memory::nebula_ptr<connection>> queue;
            core::collections::vector<idle_connection> idle;
#if RAINY_USING_WINDOWS
            implements::reactor *listener_loop{};
#endif
            std::size_t watching{0};
            core::collections::vector<connection *> active;
            core::concurrency::atomic<bool> stopping{false};
            core::concurrency::atomic<bool> force{false};
            implements::deadline shutdown_limit{(implements::deadline::max)()};
            std::size_t workers{0};
            std::size_t busy_workers{0};
        };

        class server_backend final : public implements::server_backend {
        public:
            server_backend(server_options options, core::memory::shared_ptr<foundation::io::net::ssl::context> tls,
                           const multiplexed_dispatch alternative, void *alternative_context) :
                options_(utility::move(options)), tls_(utility::move(tls)), multiplex_(alternative),
                multiplex_context_(alternative_context) {
            }

            std::error_code bind(const address &requested) override {
                foundation::concurrency::unique_lock lock(mutex_);
                if (listener_.is_open() || run_) {
                    return std::make_error_code(std::errc::address_in_use);
                }
                return listener_.bind(requested, bound_);
            }

            address local_address() const noexcept override {
                foundation::concurrency::unique_lock lock(mutex_);
                return bound_;
            }

            rain_fn serve(implements::request_dispatch dispatch) -> std::error_code override {
                core::memory::shared_ptr<server_run> run;
                {
                    foundation::concurrency::unique_lock lock(mutex_);
                    if (run_) {
                        return std::make_error_code(std::errc::operation_in_progress);
                    }
                    if (!listener_.is_open()) {
                        return std::make_error_code(std::errc::not_connected);
                    }
                    run =
                        core::memory::make_shared<server_run>(options_, tls_, utility::move(dispatch), multiplex_, multiplex_context_);
                    run_ = run;
                }

                implements::route_worker threads[worker_count];
                std::size_t started = 0;
                std::error_code error;
                try {
                    for (std::size_t i = 0; i < worker_count; ++i) {
                        foundation::concurrency::unique_lock lock(run->mutex);
                        if (run->stopping.load()) {
                            break;
                        }
                        threads[i].start([run] {
                            try {
                                run->work();
                            } catch (...) {
                                run->stop();
                            }
                            {
                                foundation::concurrency::unique_lock guard(run->mutex);
                                --run->workers;
                            }
                            run->ready.notify_all();
                        });
                        ++started;
                        ++run->workers;
                    }
                    run->listen(listener_, error);
                } catch (const std::system_error &failure) {
                    error = failure.code();
                } catch (...) {
                    error = std::make_error_code(std::errc::not_enough_memory);
                }
                run->stop();
                {
                    foundation::concurrency::unique_lock lock(mutex_);
                    listener_.close();
                    bound_ = {};
                }

                foundation::concurrency::unique_lock lock(run->mutex);
                run->queue.clear();
                run->idle.clear();
                const auto all_finished = [&] { return run->workers == 0; };
                bool finished = true;
                if (run->shutdown_limit == (implements::deadline::max)()) {
                    run->ready.wait(lock, all_finished);
                } else {
                    finished = run->ready.wait_until(lock, run->shutdown_limit, all_finished);
                }
                if (!finished) {
                    run->force.store(true);
                    for (const auto *stream: run->active) {
                        stream->interrupt();
                    }
                    run->ready.wait(lock, all_finished);
                }
                lock.unlock();
                for (std::size_t i = 0; i < started; ++i) {
                    threads[i].join();
                }
                {
                    foundation::concurrency::unique_lock state_lock(mutex_);
                    run_.reset();
                }
                if (error == std::errc::operation_canceled) {
                    error.clear();
                }
                return error;
            }

            void stop() noexcept override {
                foundation::concurrency::unique_lock lock(mutex_);
                if (run_) {
                    run_->stop();
                } else {
                    listener_.close();
                    bound_ = {};
                }
            }

        private:
            const server_options options_;
            const core::memory::shared_ptr<foundation::io::net::ssl::context> tls_;
            const multiplexed_dispatch multiplex_;
            void *const multiplex_context_;
            mutable foundation::concurrency::mutex mutex_;
            listener listener_;
            address bound_;
            core::memory::shared_ptr<server_run> run_;
        };
    }

    rain_fn make_server_backend(server_options options, std::error_code &error, multiplexed_dispatch multiplex,
                                void *multiplex_context) -> core::memory::nebula_ptr<implements::server_backend> {
        error.clear();
        if (options.protocol != protocol_policy::automatic && options.protocol != protocol_policy::http_1_1_only &&
            (!multiplex || options.protocol != protocol_policy::http_2_only)) {
            error = std::make_error_code(std::errc::protocol_not_supported);
            return {};
        }
        core::memory::shared_ptr<foundation::io::net::ssl::context> tls;
        if (options.tls) {
#if RAINY_HAS_OPENSSL
            try {
                tls = core::memory::make_shared<foundation::io::net::ssl::context>(foundation::io::net::ssl::method::tls_server);
                if ((error = configure_tls(*tls, *options.tls))) {
                    return {};
                }
                if (multiplex && options.protocol == protocol_policy::automatic) {
                    tls->set_alpn_protos({"h2", "http/1.1"});
                } else if (options.protocol == protocol_policy::http_2_only) {
                    tls->set_alpn_protos({"h2"});
                } else {
                    tls->set_alpn_protos({"http/1.1"});
                }
            } catch (const std::system_error &) {
                error =
                    foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
                return {};
            }
#else
            error = foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
            return {};
#endif
        }
        return core::memory::make_nebula<server_backend>(utility::move(options), utility::move(tls), multiplex, multiplex_context);
    }
}
