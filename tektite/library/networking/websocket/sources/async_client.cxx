/*
 * Copyright 2027 rainy-juzixiao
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
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/networking/websocket/async_client.hpp>
#include <rainy/networking/websocket/implements/async_job.hpp>
#include <rainy/networking/websocket/implements/connection.hpp>

#if RAINY_HAS_CXX20
namespace rainy::networking::websocket {
    namespace {
        using core::text::string;
        using core::text::string_view;
        using clock_type = std::chrono::steady_clock;
        using milliseconds = std::chrono::milliseconds;
        using job = implements::async_job;
        using receiver = functional::delegate<void(received_message)>;
        using foundation::concurrency::unique_lock;
    }
    struct async_client::state {

        explicit state(async_options config) : options(utility::move(config)), peer(options.connection) {
        }
        async_options options;
        client peer;
        foundation::concurrency::mutex lock;
        foundation::concurrency::condition_variable wake;
        core::collections::vector<job> jobs;
        core::collections::vector<message> inbox;
        core::collections::vector<receiver> readers;
        core::concurrency::atomic<bool> connected{false};
        core::concurrency::atomic<std::uint64_t> worker_thread{0};
        std::size_t pending_jobs{0};
        std::size_t pending_receives{0};
        bool close_pending{false};
        bool stopping = false;
        bool finished = false;
        string url, nonce;
        unsigned long long sequence = 0;
        std::size_t retries = 0;
        clock_type::time_point reconnect_at{}, ping_at{}, expires{};
        std::error_code last_error = std::make_error_code(std::errc::not_connected);

        rain_fn enqueue(job task) -> bool {
            unique_lock guard(lock);
            if (stopping || pending_jobs >= options.pending_job_limit) {
                return false;
            }
            jobs.emplace_back(utility::move(task));
            ++pending_jobs;
            wake.notify_one();
            return true;
        }

        rain_fn enqueue_receive(job task) -> bool {
            unique_lock guard(lock);
            if (stopping || pending_jobs >= options.pending_job_limit || pending_receives >= options.pending_receive_limit) {
                return false;
            }
            jobs.emplace_back(utility::move(task));
            ++pending_jobs;
            ++pending_receives;
            wake.notify_one();
            return true;
        }

        rain_fn enqueue_close(job task) -> bool {
            unique_lock guard(lock);
            if (stopping || close_pending) {
                return false;
            }
            // Explicit close keeps one reserved slot even when ordinary jobs are saturated.
            jobs.emplace_back(utility::move(task));
            ++pending_jobs;
            close_pending = true;
            wake.notify_one();
            return true;
        }

        rain_fn complete_job() noexcept -> void {
            unique_lock guard(lock);
            if (pending_jobs != 0) {
                --pending_jobs;
            }
        }

        rain_fn complete_receive() noexcept -> void {
            unique_lock guard(lock);
            if (pending_receives != 0) {
                --pending_receives;
            }
        }

        rain_fn fail_readers(std::error_code ec) -> void {
            core::collections::vector<receiver> pending;
            {
                unique_lock guard(lock);
                pending.swap(readers);
                if (pending.size() <= pending_receives) {
                    pending_receives -= pending.size();
                } else {
                    pending_receives = 0;
                }
            }
            for (auto &resolve: pending) {
                try {
                    resolve({{}, ec});
                } catch (...) {
                    // A failed resolver must not prevent settling other readers.
                }
            }
        }

        rain_fn online() -> void {
            connected.store(true);
            retries = 0;
            nonce.clear();
            ping_at = clock_type::now() + options.heartbeat_interval;
            last_error.clear();
        }

        rain_fn lost(std::error_code ec) -> void {
            connected.store(false);
            peer.abort_session();
            nonce.clear();
            last_error = ec;
            retries = options.reconnect_attempts;
            reconnect_at = clock_type::now() + options.reconnect_delay;
            if (!retries) {
                fail_readers(ec);
            }
        }

        rain_fn tick() -> void {
            auto now = clock_type::now();
            if (!connected.load()) {
                {
                    unique_lock guard(lock);
                    // Reserve the retry under the same lock as explicit close admission.
                    if (stopping || close_pending || !retries || now < reconnect_at) {
                        return;
                    }
                    --retries;
                }

                auto result = peer.connect(url);
                if (result) {
                    online();
                } else {
                    last_error = result.error();
                    reconnect_at = clock_type::now() + options.reconnect_delay;
                    if (!retries) {
                        fail_readers(last_error);
                    }
                }
                return;
            }
            if (!nonce.empty() && now >= expires) {
                lost(std::make_error_code(std::errc::timed_out));
                return;
            }
            if (options.heartbeat_interval.count() > 0 && nonce.empty() && now >= ping_at) {
                char text[32];
                auto end = core::text::to_chars(text, text + sizeof(text), ++sequence);
                nonce = string(text, static_cast<std::size_t>(end.ptr - text));
                auto sent = peer.ping(nonce);
                if (!sent) {
                    lost(sent.error());
                    return;
                }
                expires = clock_type::now() + options.pong_timeout;
            }
            message incoming;
            bool received = false;
            string pong;
            auto budget = options.connection.idle_timeout;
            if (!nonce.empty()) {
                budget = std::chrono::ceil<milliseconds>(expires - clock_type::now());
            }
            if (auto ec = peer.poll(incoming, received, pong, budget)) {
                lost(ec);
                return;
            }
            if (!nonce.empty() && nonce == pong) {
                nonce.clear();
                ping_at = clock_type::now() + options.heartbeat_interval;
            }
            if (received) {
                if (!readers.empty()) {
                    receiver resolve;
                    {
                        unique_lock guard(lock);
                        resolve = utility::move(readers.front());
                        readers.erase(readers.begin());
                        if (pending_receives != 0) {
                            --pending_receives;
                        }
                    }
                    resolve({utility::move(incoming), {}});
                } else if (inbox.size() < options.inbox_limit) {
                    inbox.emplace_back(utility::move(incoming));
                } else {
                    lost(std::make_error_code(std::errc::no_buffer_space));
                }
            }
        }

        rain_fn is_stopping() -> bool {
            unique_lock guard(lock);
            return stopping;
        }

        rain_fn dispatch(job &task, std::error_code error = {}) -> void {
            implements::dispatch_async_job(task, error, [this](std::error_code failure) { lost(failure); });
            complete_job();
        }

        rain_fn run() -> void {
            for (;;) {
                core::collections::vector<job> batch;
                {
                    unique_lock guard(lock);
                    auto ready = [&] { return stopping || !jobs.empty(); };
                    if (!connected.load()) {
                        if (retries) {
                            wake.wait_for(guard, reconnect_at - clock_type::now(), ready);
                        } else {
                            wake.wait(guard, ready);
                        }
                    }
                    if (stopping) {
                        break;
                    }
                    batch.swap(jobs);
                }
                for (auto &fn: batch) {
                    // A callback may destroy the client after the batch was acquired.
                    // Check shutdown before each subsequent operation, not just each batch.
                    dispatch(fn, is_stopping() ? std::make_error_code(std::errc::operation_canceled) : std::error_code{});
                }

                if (!is_stopping()) {
                    try {
                        tick();
                    } catch (...) {
                        try {
                            lost(std::make_error_code(std::errc::io_error));
                        } catch (...) {
                            unique_lock guard(lock);
                            stopping = true;
                        }
                    }
                }
            }

            connected.store(false);
            try {
                peer.abort_session();
            } catch (...) {
                // Still settle every accepted operation if aborting the transport fails.
            }
            fail_readers(std::make_error_code(std::errc::operation_canceled));
            core::collections::vector<job> pending;
            {
                unique_lock guard(lock);
                pending.swap(jobs);
            }
            for (auto &fn: pending) {
                dispatch(fn, std::make_error_code(std::errc::operation_canceled));
            }
            pending.clear();

            unique_lock guard(lock);
            pending_jobs = 0;
            pending_receives = 0;
            close_pending = false;
            finished = true;
            wake.notify_all();
        }
    };

    async_client::async_client(async_options options) : state_(core::memory::make_shared<state>(utility::move(options))) {
        worker_.start([keep = state_] {
            keep->worker_thread.store(core::layer::get_thread_id());
            keep->run();
        });

        // Rainy's thread wrapper cannot detach from within its own thread.
        // The worker owns the state, and an external destructor waits for finished.
        worker_.detach();
    }

    async_client::~async_client() {
        unique_lock guard(state_->lock);
        state_->stopping = true;
        state_->wake.notify_all();
        if (state_->worker_thread.load() != core::layer::get_thread_id()) {
            state_->wake.wait(guard, [this] { return state_->finished; });
        }
    }

    rain_fn async_client::is_open() const noexcept -> bool {
        return state_->connected.load();
    }

    rain_fn async_client::async_connect(string_view url) -> http::async_result {
        auto [pending, resolve, reject] = http::async_result::make();
        const bool accepted = state_->enqueue([s = state_.get(), url = string(url), resolve](std::error_code error) {
            if (error) {
                resolve(implements::operation_result(error));
                return;
            }
            if (s->connected.load()) {
                resolve(implements::operation_result(std::make_error_code(std::errc::already_connected)));
                return;
            }
            s->retries = 0;
            s->fail_readers(std::make_error_code(std::errc::operation_canceled));
            s->inbox.clear();
            s->url = url;
            auto result = s->peer.connect(url);
            if (result) {
                s->online();
            } else {
                s->last_error = result.error();
            }
            resolve(utility::move(result));
        });
        if (!accepted) {
            resolve(implements::operation_result(std::make_error_code(std::errc::resource_unavailable_try_again)));
        }
        return pending;
    }

    rain_fn async_client::async_send(message_type type, string_view payload) -> http::async_result {
        auto [pending, resolve, reject] = http::async_result::make();
        const bool accepted = state_->enqueue([s = state_.get(), type, payload = string(payload), resolve](std::error_code error) {
            if (error) {
                resolve(implements::operation_result(error));
                return;
            }
            auto result = s->peer.send(type, payload);
            if (!result && s->connected.load() && !s->peer.is_open()) {
                s->lost(result.error());
            }
            resolve(utility::move(result));
        });
        if (!accepted) {
            resolve(implements::operation_result(std::make_error_code(std::errc::resource_unavailable_try_again)));
        }
        return pending;
    }

    rain_fn async_client::async_receive() -> receive_result {
        auto [pending, resolve, reject] = receive_result::make();
        const bool accepted = state_->enqueue_receive([s = state_.get(), resolve, counted = true](std::error_code error) mutable {
            auto settle = [&](received_message value) {
                if (counted) {
                    s->complete_receive();
                    counted = false;
                }
                resolve(utility::move(value));
            };

            if (error) {
                settle({{}, error});
                return;
            }

            if (!s->inbox.empty()) {
                auto value = utility::move(s->inbox.front());
                s->inbox.erase(s->inbox.begin());
                settle({utility::move(value), {}});
            } else if (!s->connected.load() && !s->retries) {
                settle({{}, s->last_error});
            } else {
                s->readers.emplace_back(resolve);
                counted = false; // The admitted receive now belongs to readers.
            }
        });
        if (!accepted) {
            resolve({{}, std::make_error_code(std::errc::resource_unavailable_try_again)});
        }
        return pending;
    }

    rain_fn async_client::async_close(close_code code, string_view reason) -> http::async_result {
        auto [pending, resolve, reject] = http::async_result::make();
        const bool accepted = state_->enqueue_close([s = state_.get(), code, reason = string(reason), resolve](std::error_code error) {
            if (error) {
                s->retries = 0;
                if (error != std::errc::operation_canceled) {
                    s->connected.store(false);
                    s->last_error = error;
                    s->fail_readers(error);
                    s->inbox.clear();
                }
                {
                    unique_lock guard(s->lock);
                    s->close_pending = false;
                }
                resolve(implements::operation_result(error));
                return;
            }
            auto result = s->peer.close(code, reason);
            if (!s->peer.is_open()) {
                s->retries = 0;
                s->connected.store(false);
                s->last_error = std::make_error_code(std::errc::operation_canceled);
                s->fail_readers(s->last_error);
                s->inbox.clear();
            }
            {
                unique_lock guard(s->lock);
                s->close_pending = false;
            }
            resolve(utility::move(result));
        });
        if (!accepted) {
            resolve(implements::operation_result(std::make_error_code(std::errc::resource_unavailable_try_again)));
        }
        return pending;
    }
}
#endif
