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
#if defined(__APPLE__)
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
// Keep Darwin's anonymous mmap flags visible alongside the X/Open ucontext API.
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#include <rainy/networking/http/implements/reactor.hpp>

#include <cerrno>
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#if RAINY_HAS_CXX20
#include <rainy/foundation/coroutine/implements/microtask.hpp>
#endif
#include <rainy/foundation/io/io_context.hpp>
#if RAINY_USING_WINDOWS
#include <windows.h>
#include <winsock2.h>
#else
#include <poll.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>
#endif

namespace rainy::networking::http::implements {
    namespace {
        namespace net = foundation::io::net::implements;
        constexpr std::size_t client_limit = 128;
        constexpr std::size_t slots = client_limit + 1; // Allow one listener alongside the idle sessions.
        constexpr std::size_t stack_size = 512 * 1024;
#if RAINY_USING_WINDOWS
        using descriptor = WSAPOLLFD;
        using context = void *;
        struct native_wake_event {
            HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);

            ~native_wake_event() {
                if (handle) {
                    CloseHandle(handle);
                }
            }

            native_wake_event() = default;
            native_wake_event(const native_wake_event &) = delete;
            native_wake_event &operator=(const native_wake_event &) = delete;
        };
#else
        using descriptor = pollfd;
        using context = ucontext_t;
#endif
        struct session;
        thread_local session *running = nullptr;

#if RAINY_HAS_CXX20
        rain_fn has_pending_microtasks() noexcept -> bool {
            return foundation::coroutine::microtask_executor::has_pending();
        }

        rain_fn flush_microtasks() -> void {
            foundation::coroutine::flush();
        }
#else
        rain_fn has_pending_microtasks() noexcept -> bool {
            return false;
        }

        rain_fn flush_microtasks() noexcept -> void {
        }
#endif

        struct session {
            context caller{}, callee{};
            descriptor wait{net::invalid_socket_value, 0, 0};
            net::deadline until{};
            const core::concurrency::atomic<bool> *cancel = nullptr;
            const core::concurrency::atomic<bool> *completion = nullptr;
            reactor::readiness ready = nullptr;
            void *value = nullptr;
            bool done = false;
            bool interrupted = false;
            reactor::operation job;
            reactor::operation failed;

#if RAINY_USING_WINDOWS
            net::native_wake owner_wake{};

            static rain_fn WINAPI enter(void *) -> VOID {
                execute();
            }

            explicit session(reactor::operation fn) : job(utility::move(fn)) {
                callee = CreateFiberEx(0, stack_size, FIBER_FLAG_FLOAT_SWITCH, enter, nullptr);
                if (!callee) {
                    throw std::bad_alloc{};
                }
            }

            ~session() {
                DeleteFiber(callee);
            }

            rain_fn yield() noexcept -> void {
                SwitchToFiber(caller);
            }

            rain_fn resume() noexcept -> void {
                caller = GetCurrentFiber();
                SwitchToFiber(callee);
            }
#else
            void *allocation{};
            std::size_t bytes{};

// Darwin deprecates ucontext. Sessions still need same-thread, stackful suspension.
#if RAINY_USING_MACOS && (RAINY_USING_CLANG || RAINY_USING_LLVM_GCC)
#define RAINY_HTTP_UCONTEXT_CALL(expr)                                                                                                \
    _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wdeprecated-declarations\"")                                \
        expr _Pragma("clang diagnostic pop")
#else
#define RAINY_HTTP_UCONTEXT_CALL(expr) expr
#endif

            explicit session(reactor::operation fn) : job(utility::move(fn)) {
                const auto page = static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
                bytes = page + stack_size;
                if (RAINY_HTTP_UCONTEXT_CALL(getcontext(&callee)) != 0) {
                    throw std::system_error(errno, std::generic_category());
                }
                allocation = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (allocation == MAP_FAILED) {
                    throw std::bad_alloc{};
                }
                if (mprotect(allocation, page, PROT_NONE) != 0) {
                    const int error = errno;
                    munmap(allocation, bytes);
                    throw std::system_error(error, std::generic_category());
                }
                callee.uc_stack.ss_sp = static_cast<char *>(allocation) + page;
                callee.uc_stack.ss_size = stack_size;
                callee.uc_stack.ss_flags = 0;
                callee.uc_link = &caller;
                RAINY_HTTP_UCONTEXT_CALL(makecontext(&callee, execute, 0));
            }

            ~session() {
                munmap(allocation, bytes);
            }

            rain_fn yield() noexcept -> void {
                if (RAINY_HTTP_UCONTEXT_CALL(swapcontext(&callee, &caller)) != 0) {
                    std::terminate();
                }
            }

            rain_fn resume() noexcept -> void {
                if (RAINY_HTTP_UCONTEXT_CALL(swapcontext(&caller, &callee)) != 0) {
                    std::terminate();
                }
            }

#undef RAINY_HTTP_UCONTEXT_CALL
#endif
            static rain_fn execute() noexcept -> void {
                // Exceptions cannot cross a fiber or ucontext boundary.
                try {
                    running->job();
                } catch (...) {
                    if (running->failed) {
                        try {
                            running->failed();
                        } catch (...) {
                            // The session must still hand control back to its caller.
                        }
                    }
                }
                running->done = true;
                running->yield();
            }

            static rain_fn pause(net::native_socket_t socket, short events, net::deadline until,
                                 const core::concurrency::atomic<bool> *cancel = nullptr,
                                 const core::concurrency::atomic<bool> *completion = nullptr) noexcept -> void {
                running->completion = completion;
                running->cancel = cancel;
                running->wait = {socket, events, 0};
                running->until = until;
                running->yield();
            }

            rain_fn run(
#if RAINY_USING_WINDOWS
                net::native_wake wake
#endif
                ) noexcept -> void {
                auto *previous = running;
                running = this;
                auto hook = net::exchange_wait_hook(pause);
#if RAINY_USING_WINDOWS
                owner_wake = wake;
                auto previous_wake = net::exchange_native_wake(wake);
#endif
                resume();
                net::exchange_wait_hook(hook);
#if RAINY_USING_WINDOWS
                net::exchange_native_wake(previous_wake);
#endif
                running = previous;
            }
        };
    }

    struct reactor::state {
#if RAINY_USING_WINDOWS
        // Destroyed after the sessions so it outlives every suspended native request.
        native_wake_event wake_event;
#endif
        core::collections::vector<core::memory::nebula_ptr<session>> sessions;
#if RAINY_USING_WINDOWS
        bool converted = false;
#endif
        state() {
            sessions.reserve(slots);
#if RAINY_USING_WINDOWS
            if (!IsThreadAFiber()) {
                if (!ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH)) {
                    throw std::bad_alloc{};
                }
                converted = true;
            }
#endif
        }

        ~state() {
#if RAINY_USING_WINDOWS
            if (converted) {
                ConvertFiberToThread();
            }
#endif
        }
    };

    reactor::reactor() : state_(core::memory::make_nebula<state>()) {
    }

    reactor::~reactor() = default;

    rain_fn reactor::empty() const noexcept -> bool {
        return state_->sessions.empty();
    }

    rain_fn reactor::full() const noexcept -> bool {
        return state_->sessions.size() == slots;
    }

    rain_fn reactor::active() noexcept -> bool {
        return running != nullptr;
    }

#if RAINY_USING_WINDOWS
    rain_fn reactor::current_wake() noexcept -> void * {
        return running ? running->owner_wake : nullptr;
    }

    rain_fn reactor::notify() const noexcept -> void {
        if (state_->wake_event.handle) {
            SetEvent(state_->wake_event.handle);
        }
    }
#endif

    rain_fn reactor::suspend() noexcept -> void {
        session::pause(net::invalid_socket_value, 0, {});
    }

    rain_fn reactor::suspend_until(void *value, readiness ready) noexcept -> bool {
        running->interrupted = false;
        running->ready = ready;
        running->value = value;
        suspend();
        running->ready = nullptr;
        running->value = nullptr;
        return !running->interrupted;
    }

    rain_fn reactor::start(operation fn, operation failed) -> void {
        if (full()) {
            throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
        }
        auto entry = core::memory::make_nebula<session>(utility::move(fn));
        entry->failed = utility::move(failed);
#if RAINY_USING_WINDOWS
        entry->run(state_->wake_event.handle);
#else
        entry->run();
#endif
        if (!entry->done) {
            state_->sessions.emplace_back(utility::move(entry));
        }
    }

    rain_fn reactor::advance(bool interrupt_routes) -> void {
        if (empty()) {
            return;
        }
        auto &entries = state_->sessions;
        descriptor fds[slots];
        session *owners[slots];
        std::size_t count = 0;
        bool native = false;
        auto now = net::clock::now();
        // Bound the wait for external notifications and new admissions.
        auto wake = now + std::chrono::milliseconds{5};
        for (auto &s: entries) {
            if (s->completion) {
                native = true;
                if (s->completion->load() || (s->cancel && s->cancel->load())) {
                    wake = now;
                }
                if (s->until < wake) {
                    wake = s->until;
                }
            } else if (s->wait.fd != net::invalid_socket_value) {
                fds[count] = s->wait;
                owners[count++] = s.get();
                if (s->until < wake) {
                    wake = s->until;
                }
            } else {
                wake = (core::algorithm::min)(wake, now + std::chrono::milliseconds{1});
            }
        }
        const auto timeout = wake <= now ? 0 : static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(wake - now).count());
        if (count) {
#if RAINY_USING_WINDOWS
            const auto result = WSAPoll(fds, static_cast<ULONG>(count), timeout);
#else
            const auto result = ::poll(fds, count, timeout);
#endif
            for (std::size_t i = 0; i < count; ++i) {
                owners[i]->wait.revents = result < 0 ? POLLERR : fds[i].revents;
            }
        }
        const bool pending = has_pending_microtasks();
        if (native) {
#if RAINY_USING_WINDOWS
            net::drain_native(state_->wake_event.handle, count || pending ? 0 : timeout);
#else
            net::drain_native(count || pending ? 0 : timeout);
#endif
        } else if (!count && timeout && !pending) {
#if RAINY_USING_WINDOWS
            // Suspended protocol drivers have no outstanding IOCP request, but their
            // network event and outbound queue can both wake this reactor.
            if (state_->wake_event.handle) {
                WaitForSingleObject(state_->wake_event.handle, static_cast<DWORD>(timeout));
            } else
#endif
            {
                foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{timeout});
            }
        }
        try {
            flush_microtasks();
        } catch (...) {
            // An unrelated callback cannot unwind a reactor with pending native I/O.
        }
        now = net::clock::now();
        for (auto it = entries.begin(); it != entries.end();) {
            auto &s = **it;
            // Only a suspended user route can be abandoned. Native operations
            // must still resume through their original completion.
            const bool ready = s.ready && s.ready(s.value);
            s.interrupted = interrupt_routes && s.ready && !ready;
            if (s.ready ? (s.interrupted || ready)
                        : ((s.completion ? s.completion->load() : s.wait.fd == net::invalid_socket_value) || s.wait.revents ||
                           now >= s.until || (s.cancel && s.cancel->load()))) {
#if RAINY_USING_WINDOWS
                s.run(state_->wake_event.handle);
#else
                s.run();
#endif
            }
            if (s.done) {
                it = entries.erase(it);
            } else {
                ++it;
            }
        }
    }

    namespace {
        class client_loop {
            foundation::io::io_context io_context_;
            core::concurrency::atomic<std::size_t> outstanding{0};
            core::concurrency::atomic<bool> stopping{false};
            foundation::concurrency::thread thread;
            // Accessed and destroyed only on the context thread.
            core::memory::nebula_ptr<reactor> loop;

        public:
            client_loop() {
                io_context_.get_executor().on_work_started();
                thread.start([this] {
                    while (!stopping.load() || outstanding.load()) {
                        if (!loop || loop->empty()) {
                            io_context_.run_one();
                        } else {
                            for (unsigned i = 0; i < 32 && !loop->full() && io_context_.poll_one(); ++i) {
                            }
                            loop->advance();
                        }
                    }
                    loop.reset();
                });
            }

            ~client_loop() {
                stopping.store(true);
                // Posting during static teardown may access destroyed handler tracking state.
                if (!outstanding.load()) {
                    io_context_.stop();
                }
                thread.join();
                io_context_.get_executor().on_work_finished();
                io_context_.stop();
            }

            rain_fn post(reactor::operation op, reactor::operation failed) -> bool {
                if (outstanding.fetch_add(1) >= client_limit) {
                    outstanding.fetch_sub(1);
                    return false;
                }
                try {
                    auto failure = core::memory::make_shared<reactor::operation>(utility::move(failed));
                    io_context_.get_executor().post(
                        [this, task = utility::move(op), failure]() mutable {
                            try {
                                if (!loop) {
                                    // A failed initialization rejects only this admission.
                                    loop = core::memory::make_nebula<reactor>();
                                }
                                loop->start(
                                    [this, job = utility::move(task)]() mutable {
                                        job();
                                        outstanding.fetch_sub(1);
                                    },
                                    [this, failure] {
                                        outstanding.fetch_sub(1);
                                        (*failure)();
                                    });
                            } catch (...) {
                                outstanding.fetch_sub(1);
                                (*failure)();
                            }
                        },
                        core::memory::allocator<unsigned char>{});
                } catch (...) {
                    outstanding.fetch_sub(1);
                    throw;
                }
                return true;
            }
        };
    }

    rain_fn reactor::submit(operation job, operation failed) -> bool {
        static client_loop loop;
        return loop.post(utility::move(job), utility::move(failed));
    }
}
