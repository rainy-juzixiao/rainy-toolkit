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
    const std::error_category &promise_category() noexcept {
        struct category final : std::error_category {
            const char *name() const noexcept override {
                return "rainy.promise";
            }
            // std::error_category requires this exact virtual return type.
            std::string message(int code) const override {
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
    std::error_code make_error_code(promise_errc e) noexcept {
        return {static_cast<int>(e), promise_category()};
    }

    namespace implements {
        struct queue {
            concurrency::mutex lock;
            callback_queue<move_only_delegate<void()>> jobs;
        };
        thread_local auto local_queue = core::memory::make_shared<queue>();
        thread_local auto local = core::memory::make_shared<microtask_executor>();
        core::memory::shared_ptr<executor> current() {
            return local;
        }
    }
    microtask_executor::microtask_executor() : q(implements::local_queue) {
    }
    void microtask_executor::post(move_only_delegate<void()> cb) {
        concurrency::lock_guard g(q->lock);
        q->jobs.push_back(utility::move(cb));
    }
    bool microtask_executor::has_pending() {
        auto q = implements::local->q;
        concurrency::lock_guard g(q->lock);
        return !q->jobs.empty();
    }
    std::size_t microtask_executor::drain_current_thread() {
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
    executor &inline_executor() noexcept {
        struct immediate : executor {
            void post(move_only_delegate<void()> cb) override {
                cb();
            }
        };
        static immediate ex;
        return ex;
    }
}
