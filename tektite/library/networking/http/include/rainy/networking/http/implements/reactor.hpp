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
#ifndef RAINY_NETWORKING_HTTP_IMPLEMENTS_REACTOR_HPP
#define RAINY_NETWORKING_HTTP_IMPLEMENTS_REACTOR_HPP
#include <rainy/core/functional/delegate.hpp>
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/wait_hook.hpp>

namespace rainy::networking::http::implements {
    // Sessions stay on their owning thread. Suspending preserves the codec, middleware
    // and TLS call frames, including references to the current request.
    class reactor {
    public:
        using operation = functional::move_only_delegate<void()>;
        reactor();
        ~reactor();
        reactor(const reactor &) = delete;
        reactor &operator=(const reactor &) = delete;
        RAINY_NODISCARD rain_fn empty() const noexcept -> bool;
        RAINY_NODISCARD rain_fn full() const noexcept -> bool;
        rain_fn start(operation job, operation failed = {}) -> void;
        rain_fn advance(bool interrupt_routes = false) -> void;
        RAINY_NODISCARD static rain_fn active() noexcept -> bool;
        static rain_fn suspend() noexcept -> void;
#if RAINY_USING_WINDOWS
        RAINY_NODISCARD static rain_fn current_wake() noexcept -> void *;
        rain_fn notify() const noexcept -> void;
#endif
        RAINY_NODISCARD static rain_fn submit(operation job, operation failed) -> bool;
        using readiness = bool (*)(void *);
        static rain_fn suspend_until(void *value, readiness ready) noexcept -> bool;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
    };

    // The worker owns its microtask queue. Release transport ownership before
    // draining continuations that outlive a forced shutdown.
    class route_worker {
    public:
        rain_fn start(reactor::operation job) -> void;
        rain_fn join() -> void;

    private:
        foundation::concurrency::thread thread_;
        enum class status {
            running,
            finished,
            draining
        };
        core::concurrency::atomic<status> status_{status::running};
    };

    template <typename Ty1, typename Ty2, typename Fx>
    rain_fn wait_ready(Ty1 &lock, Ty2 &changed, std::chrono::steady_clock::time_point limit, Fx ready) -> bool {
        if (!reactor::active()) {
            if (limit == (std::chrono::steady_clock::time_point::max)()) {
                changed.wait(lock, ready);
                return true;
            }
            return changed.wait_until(lock, limit, ready);
        }
        while (!ready()) {
            if (std::chrono::steady_clock::now() >= limit) {
                return false;
            }
            lock.unlock();
            reactor::suspend();
            lock.lock();
        }
        return true;
    }
}
#endif
