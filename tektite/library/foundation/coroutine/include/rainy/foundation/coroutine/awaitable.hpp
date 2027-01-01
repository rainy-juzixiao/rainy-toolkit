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
#ifndef RAINY_FOUNDATION_COROUTINE_AWAITABLE_HPP
#define RAINY_FOUNDATION_COROUTINE_AWAITABLE_HPP
#include <coroutine>
#include <rainy/foundation/coroutine/promise.hpp>

namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Resumes a coroutine when its promise settles.
     * \lang simp-chinese
     * @brief 异步结果结算后恢复协程。
     */
    template <typename Ty>
    struct awaitable_wrapper {
        promise<Ty> result;
        std::exception_ptr failure;

        /**
         * \lang english
         * @brief Checks whether suspension can be skipped.
         * \lang simp-chinese
         * @brief 检查能否跳过挂起。
         */
        rain_fn await_ready() const noexcept -> bool {
            return !result.is_pending();
        }

        /**
         * \lang english
         * @brief Registers the continuation before suspension.
         * \lang simp-chinese
         * @brief 在挂起前登记续接。
         */
        rain_fn await_suspend(std::coroutine_handle<> h) -> void {
            auto keep = result;

            keep.observe([this, h](auto x) {
                failure = x.error;
                h.resume();
            });
        }

        /**
         * \lang english
         * @brief Continues execution and propagates any failure.
         * \lang simp-chinese
         * @brief 继续执行并传递失败。
         */
        rain_fn await_resume() -> Ty {
            if (failure) {
                std::rethrow_exception(failure);
            }

            return result.get();
        }
    };

    /**
     * \lang english
     * @brief Adapts a promise for co_await.
     * \lang simp-chinese
     * @brief 将异步结果转换为可等待对象。
     */
    template <typename Ty>
    rain_fn await(promise<Ty> p) -> awaitable_wrapper<Ty> {
        return awaitable_wrapper<Ty>{p, {}};
    }
}

namespace rainy::foundation::coroutine::implements {
    struct completion {
        concurrency::mutex lock;
        std::coroutine_handle<> parent{};
        bool finished = false;

        rain_fn attach(std::coroutine_handle<> h) -> bool {
            concurrency::lock_guard g(lock);

            if (finished) {
                return false;
            }

            parent = h;
            return true;
        }

        rain_fn finish() -> void {
            concurrency::unique_lock g(lock);

            finished = true;
            auto h = parent;
            g.unlock();

            if (h) {
                h.resume();
            }
        }
    };

    template <typename Ty>
    struct channel {
        decltype(promise<Ty>::make()) endpoints = promise<Ty>::make();

        rain_fn return_value(Ty v) -> void {
            core::container::get<1>(endpoints)(utility::move(v));
        }
    };

    template <>
    struct channel<void> {
        decltype(promise<void>::make()) endpoints = promise<void>::make();

        rain_fn return_void() -> void {
            core::container::get<1>(endpoints)();
        }
    };

    template <typename Ty>
    struct task_final_awaiter {
        core::memory::shared_ptr<completion> signal;

        rain_fn await_ready() const noexcept -> bool {
            return false;
        }

        rain_fn await_suspend(std::coroutine_handle<>) const noexcept -> bool {
            signal->finish();
            return false;
        }

        rain_fn await_resume() const noexcept -> void {
        }
    };

    struct yield_awaiter : std::suspend_always {
        rain_fn await_suspend(std::coroutine_handle<> h) const -> void {
            current()->post([h] { h.resume(); });
        }
    };
}

namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Resumes in a later microtask.
     * \lang simp-chinese
     * @brief 在后续微任务中恢复执行。
     */
    inline rain_fn yield_to_microtask() noexcept -> implements::yield_awaiter {
        return implements::yield_awaiter{};
    }

    /**
     * \lang english
     * @brief Starts eagerly and supports a single direct await.
     * \lang simp-chinese
     * @brief 立即启动，允许直接等待一次。
     */
    template <typename Ty = void>
    class task {
    public:
        /**
         * \lang english
         * @brief Starts eagerly and supports a single direct await.
         * \lang simp-chinese
         * @brief 立即启动，允许直接等待一次。
         */
        task(task &&) = default;

        /**
         * \lang english
         * @brief Manages the coroutine's result and continuation.
         * \lang simp-chinese
         * @brief 管理协程结果及续接。
         */
        struct promise_type : implements::channel<Ty> {
            core::memory::shared_ptr<implements::completion> signal = core::memory::make_shared<implements::completion>();

            /**
             * \lang english
             * @brief Creates the task sharing this result.
             * \lang simp-chinese
             * @brief 创建共享此结果的任务。
             */
            rain_fn get_return_object() -> task {
                return task(core::container::get<0>(this->endpoints), signal);
            }

            /**
             * \lang english
             * @brief Starts the task immediately.
             * \lang simp-chinese
             * @brief 立即启动任务。
             */
            rain_fn initial_suspend() const noexcept -> std::suspend_never {
                return {};
            }

            /**
             * \lang english
             * @brief Rejects the result with the active exception.
             * \lang simp-chinese
             * @brief 使用当前异常拒绝结果。
             */
            rain_fn unhandled_exception() noexcept -> void {
                core::container::get<2>(this->endpoints)(std::current_exception());
            }

            /**
             * \lang english
             * @brief Publishes completion and resumes the parent.
             * \lang simp-chinese
             * @brief 发布完成状态并恢复父协程。
             */
            rain_fn final_suspend() const noexcept -> implements::task_final_awaiter<Ty> {
                return implements::task_final_awaiter<Ty>{signal};
            }
        };

        /**
         * \lang english
         * @brief Checks whether suspension can be skipped.
         * \lang simp-chinese
         * @brief 检查能否跳过挂起。
         */
        rain_fn await_ready() const noexcept -> bool {
            return false;
        }

        /**
         * \lang english
         * @brief Registers the continuation before suspension.
         * \lang simp-chinese
         * @brief 在挂起前登记续接。
         */
        rain_fn await_suspend(std::coroutine_handle<> parent) -> bool {
            if (utility::exchange(consumed, true)) {
                throw core::exceptions::logic::logic_error("task already awaited");
            }

            auto s = signal;
            return s->attach(parent);
        }

        /**
         * \lang english
         * @brief Continues execution and propagates any failure.
         * \lang simp-chinese
         * @brief 继续执行并传递失败。
         */
        rain_fn await_resume() -> Ty {
            return result.get();
        }

        /**
         * \lang english
         * @brief Returns a shared view of the task result.
         * \lang simp-chinese
         * @brief 返回任务结果的共享视图。
         */
        rain_fn as_promise() const -> promise<Ty> {
            return result;
        }

    private:
        promise<Ty> result;
        core::memory::shared_ptr<implements::completion> signal;
        bool consumed = false;

        /**
         * \lang english
         * @brief Starts eagerly and supports a single direct await.
         * \lang simp-chinese
         * @brief 立即启动，允许直接等待一次。
         */
        task(promise<Ty> p, core::memory::shared_ptr<implements::completion> s) : result(p), signal(s) {
        }
    };
}

#endif
