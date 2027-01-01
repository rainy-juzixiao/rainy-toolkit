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
#include <rainy/foundation/coroutine/promise.hpp>

namespace rainy::foundation::coroutine {
    rain_fn promise_category() noexcept -> const std::error_category & {
        struct category final : std::error_category {
            rain_fn name() const noexcept -> const char * override {
                return "rainy.promise";
            }

            // std::error_category requires this exact virtual return type.
            rain_fn message(int code) const -> std::string override {
                switch (code) {
                    case 1:
                        return "already settled";

                    case 2:
                        return "no executor";

                    case 3:
                        return "broken chain";

                    default:
                        return "unknown promise error";
                }
            }
        };

        static category c;
        return c;
    }

    rain_fn make_error_code(promise_errc e) noexcept -> std::error_code {
        return {static_cast<int>(e), promise_category()};
    }
}

namespace rainy::foundation::coroutine::implements {
    struct queue {
        concurrency::mutex lock;
        callback_queue<move_only_delegate<void()>> jobs;
    };

    thread_local auto local_queue = core::memory::make_shared<queue>();
    thread_local auto local = core::memory::make_shared<microtask_executor>();

    rain_fn current() -> core::memory::shared_ptr<executor> {
        return local;
    }
}

namespace rainy::foundation::coroutine {
    microtask_executor::microtask_executor() : q(implements::local_queue) {
    }

    rain_fn microtask_executor::post(move_only_delegate<void()> cb) -> void {
        concurrency::lock_guard g(q->lock);
        q->jobs.push_back(utility::move(cb));
    }

    rain_fn microtask_executor::has_pending() -> bool {
        auto q = implements::local->q;
        concurrency::lock_guard g(q->lock);
        return !q->jobs.empty();
    }

    rain_fn microtask_executor::drain_current_thread() -> std::size_t {
        auto q = implements::local->q;
        std::size_t n = 0;

        for (;;) {
            concurrency::unique_lock g(q->lock);
            if (q->jobs.empty()) {
                return n;
            }

            auto fn = q->jobs.take();
            g.unlock();
            fn();
            ++n;
        }
    }

    rain_fn inline_executor() noexcept -> executor & {
        struct immediate : executor {
            rain_fn post(move_only_delegate<void()> cb) -> void override {
                cb();
            }
        };

        static immediate ex;
        return ex;
    }
}
