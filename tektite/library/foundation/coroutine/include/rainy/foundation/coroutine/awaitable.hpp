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
    template <class T>
    struct awaitable_wrapper {
        promise<T> result;
        std::exception_ptr failure;
        /**
         * \lang english
         * @brief Checks whether suspension can be skipped.
         * \lang simp-chinese
         * @brief 检查能否跳过挂起。
         */
        bool await_ready() const noexcept {
            return !result.is_pending();
        }
        /**
         * \lang english
         * @brief Registers the continuation before suspension.
         * \lang simp-chinese
         * @brief 在挂起前登记续接。
         */
        void await_suspend(std::coroutine_handle<> h) {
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
        T await_resume() {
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
    template <class T>
    auto await(promise<T> p) {
        return awaitable_wrapper<T>{p, {}};
    }
    /**
     * \lang english
     * @brief Resumes in a later microtask.
     * \lang simp-chinese
     * @brief 在后续微任务中恢复执行。
     */
    inline auto yield_to_microtask() noexcept {
        struct yield : std::suspend_always {
            /**
             * \lang english
             * @brief Registers the continuation before suspension.
             * \lang simp-chinese
             * @brief 在挂起前登记续接。
             */
            void await_suspend(std::coroutine_handle<> h) const {
                implements::current()->post([h] { h.resume(); });
            }
        };
        return yield{};
    }
    namespace implements {
        struct completion {
            concurrency::mutex lock;
            std::coroutine_handle<> parent{};
            bool finished = false;
            bool attach(std::coroutine_handle<> h) {
                concurrency::lock_guard g(lock);
                if (finished) {
                    return false;
                }
                parent = h;
                return true;
            }
            void finish() {
                concurrency::unique_lock g(lock);
                finished = true;
                auto h = parent;
                g.unlock();
                if (h) {
                    h.resume();
                }
            }
        };
        template <class T>
        struct channel {
            decltype(promise<T>::make()) endpoints = promise<T>::make();
            void return_value(T v) {
                core::container::get<1>(endpoints)(utility::move(v));
            }
        };
        template <>
        struct channel<void> {
            decltype(promise<void>::make()) endpoints = promise<void>::make();
            void return_void() {
                core::container::get<1>(endpoints)();
            }
        };
    }
    /**
     * \lang english
     * @brief Starts eagerly and supports a single direct await.
     * \lang simp-chinese
     * @brief 立即启动，允许直接等待一次。
     */
    template <class T = void>
    class task {
        promise<T> result;
        core::memory::shared_ptr<implements::completion> signal;
        bool consumed = false;
        /**
         * \lang english
         * @brief Starts eagerly and supports a single direct await.
         * \lang simp-chinese
         * @brief 立即启动，允许直接等待一次。
         */
        task(promise<T> p, core::memory::shared_ptr<implements::completion> s) : result(p), signal(s) {
        }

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
        struct promise_type : implements::channel<T> {
            core::memory::shared_ptr<implements::completion> signal = core::memory::make_shared<implements::completion>();
            /**
             * \lang english
             * @brief Creates the task sharing this result.
             * \lang simp-chinese
             * @brief 创建共享此结果的任务。
             */
            task get_return_object() {
                return task(core::container::get<0>(this->endpoints), signal);
            }
            /**
             * \lang english
             * @brief Starts the task immediately.
             * \lang simp-chinese
             * @brief 立即启动任务。
             */
            std::suspend_never initial_suspend() const noexcept {
                return {};
            }
            /**
             * \lang english
             * @brief Rejects the result with the active exception.
             * \lang simp-chinese
             * @brief 使用当前异常拒绝结果。
             */
            void unhandled_exception() noexcept {
                core::container::get<2>(this->endpoints)(std::current_exception());
            }
            /**
             * \lang english
             * @brief Publishes completion and resumes the parent.
             * \lang simp-chinese
             * @brief 发布完成状态并恢复父协程。
             */
            auto final_suspend() const noexcept {
                struct final_awaiter {
                    core::memory::shared_ptr<implements::completion> signal;
                    /**
                     * \lang english
                     * @brief Checks whether suspension can be skipped.
                     * \lang simp-chinese
                     * @brief 检查能否跳过挂起。
                     */
                    bool await_ready() const noexcept {
                        return false;
                    }
                    /**
                     * \lang english
                     * @brief Registers the continuation before suspension.
                     * \lang simp-chinese
                     * @brief 在挂起前登记续接。
                     */
                    bool await_suspend(std::coroutine_handle<>) const noexcept {
                        signal->finish();
                        return false;
                    }
                    /**
                     * \lang english
                     * @brief Continues execution and propagates any failure.
                     * \lang simp-chinese
                     * @brief 继续执行并传递失败。
                     */
                    void await_resume() const noexcept {
                    }
                };
                return final_awaiter{signal};
            }
        };
        /**
         * \lang english
         * @brief Checks whether suspension can be skipped.
         * \lang simp-chinese
         * @brief 检查能否跳过挂起。
         */
        bool await_ready() const noexcept {
            return false;
        }
        /**
         * \lang english
         * @brief Registers the continuation before suspension.
         * \lang simp-chinese
         * @brief 在挂起前登记续接。
         */
        bool await_suspend(std::coroutine_handle<> parent) {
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
        T await_resume() {
            return result.get();
        }
        /**
         * \lang english
         * @brief Returns a shared view of the task result.
         * \lang simp-chinese
         * @brief 返回任务结果的共享视图。
         */
        promise<T> as_promise() const {
            return result;
        }
    };
}
#endif
