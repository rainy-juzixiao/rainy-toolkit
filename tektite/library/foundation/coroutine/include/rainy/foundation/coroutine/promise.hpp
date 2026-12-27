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
#ifndef RAINY_FOUNDATION_COROUTINE_PROMISE_HPP
#define RAINY_FOUNDATION_COROUTINE_PROMISE_HPP
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/container/tuple.hpp>
#include <rainy/core/memory/allocator.hpp>
#include <rainy/foundation/coroutine/implements/microtask.hpp>
#include <rainy/foundation/coroutine/implements/settle_state.hpp>
namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Shared single-settlement result with asynchronous continuations.
     * \lang simp-chinese
     * @brief 可共享且只结算一次的异步结果。
     */
    template <class T>
    class promise {
        using V = implements::box<T>;
        using O = implements::outcome<T>;
        core::memory::shared_ptr<implements::node<T>> state = core::memory::make_shared<implements::node<T>>();
        template <class>
        friend class promise;
        struct producer {
            core::memory::shared_ptr<implements::node<T>> target;
            ~producer() {
                if (target) {
                    concurrency::unique_lock guard(target->lock);
                    if (target->ready) {
                        return;
                    }
                    guard.unlock();
                    target->finish({{},
                                    std::make_exception_ptr(
                                        core::exceptions::runtime::system_error(make_error_code(promise_errc::broken_chain)))});
                }
            }
        };
        void fail(std::exception_ptr e) const {
            state->finish({{}, e ? e : std::make_exception_ptr(core::exceptions::logic::logic_error("empty rejection"))});
        }
        void put(V v = {}) const {
            try {
                state->finish({core::memory::make_shared<V>(utility::move(v)), {}});
            } catch (...) {
                fail(std::current_exception());
            }
        }

    public:
        using value_type = T;
        using allocator_type = core::memory::allocator<unsigned char>;
        /**
         * \lang english
         * @brief Returns the pending result, resolver and rejecter.
         * \lang simp-chinese
         * @brief 返回待定结果、兑现函数和拒绝函数。
         */
        static auto make() {
            promise p;
            auto owner = core::memory::make_shared<producer>();
            owner->target = p.state;
            functional::delegate<void(std::exception_ptr)> bad = [owner, p](auto e) { p.fail(e); };
            if constexpr (type_traits::type_relations::is_void_v<T>) {
                return core::container::make_tuple(p, functional::delegate<void()>([owner, p] { p.put(); }), bad);
            } else {
                return core::container::make_tuple(p, functional::delegate<void(V)>([owner, p](V v) { p.put(utility::move(v)); }),
                                                   bad);
            }
        }
        /**
         * \lang english
         * @brief Creates a fulfilled result.
         * \lang simp-chinese
         * @brief 创建已兑现的结果。
         */
        static promise resolve(V v = {}) {
            promise p;
            p.put(utility::move(v));
            return p;
        }
        /**
         * \lang english
         * @brief Creates a rejection carrying an exception.
         * \lang simp-chinese
         * @brief 创建携带异常的拒绝结果。
         */
        static promise reject(std::exception_ptr e) {
            promise p;
            p.fail(e);
            return p;
        }
        /**
         * \lang english
         * @brief Wraps an error code in a system_error rejection.
         * \lang simp-chinese
         * @brief 将错误码包装为系统异常并拒绝。
         */
        static promise rejected(std::error_code e) {
            return reject(std::make_exception_ptr(core::exceptions::runtime::system_error(e)));
        }
        /**
         * \lang english
         * @brief Checks whether settlement is outstanding.
         * \lang simp-chinese
         * @brief 检查是否仍在等待结算。
         */
        bool is_pending() const noexcept {
            concurrency::lock_guard g(state->lock);
            return !state->ready;
        }
        /**
         * \lang english
         * @brief Checks for successful completion.
         * \lang simp-chinese
         * @brief 检查是否已成功兑现。
         */
        bool is_fulfilled() const noexcept {
            concurrency::lock_guard g(state->lock);
            return bool(state->data.value);
        }
        /**
         * \lang english
         * @brief Checks for exceptional completion.
         * \lang simp-chinese
         * @brief 检查是否已被拒绝。
         */
        bool is_rejected() const noexcept {
            concurrency::lock_guard g(state->lock);
            return bool(state->data.error);
        }
        /**
         * \lang english
         * @brief Blocks without draining the event queue.
         * \lang simp-chinese
         * @brief 阻塞等待，不驱动事件队列。
         */
        void wait() const {
            concurrency::unique_lock g(state->lock);
            state->cv.wait(g, [this] { return state->ready; });
        }
        /**
         * \lang english
         * @brief Waits and returns the value or rethrows the rejection.
         * \lang simp-chinese
         * @brief 等待并返回结果，若失败则重新抛出异常。
         */
        T get() const {
            wait();
            if (auto e = state->data.error) {
                std::rethrow_exception(e);
            }
            if constexpr (!type_traits::type_relations::is_void_v<T>) {
                return *state->data.value;
            }
        }

    private:
        core::memory::shared_ptr<executor> inherited;
        core::memory::shared_ptr<executor> select(executor *ex) const {
            if (ex) {
                return {ex, [](executor *) {}};
            }
            return inherited ? inherited : implements::current();
        }
        template <class F>
        void invoke(F &&f) const {
            using R = type_traits::properties::invoke_result_t<F>;
            if constexpr (type_traits::type_relations::is_void_v<R>) {
                f();
                put();
            } else if constexpr (implements::is_promise<type_traits::other_trans::decay_t<R>>::value) {
                auto inner = f();
                if (inner.state == state) {
                    throw core::exceptions::logic::logic_error("promise cycle");
                }
                inner.observe([p = *this](O x) { p.state->finish(x); });
            } else {
                put(f());
            }
        }
        template <class U, class F>
        promise<U> chain(F &&fn, executor *ex) const {
            promise<U> next;
            next.inherited = select(ex);
            observe(
                [next, fn = utility::move(fn)](O x) mutable {
                    try {
                        fn(next, x);
                    } catch (...) {
                        next.fail(std::current_exception());
                    }
                },
                next.inherited);
            return next;
        }

    public:
        /**
         * \lang english
         * @brief Schedules one observer for either terminal state.
         * \lang simp-chinese
         * @brief 为两种终态注册一次性观察者。
         */
        template <class F>
        void observe(F &&f, core::memory::shared_ptr<executor> ex = {}) const {
            auto fn = core::memory::make_shared<type_traits::other_trans::decay_t<F>>(utility::forward<F>(f));
            auto once = core::memory::make_shared<core::concurrency::atomic_bool>(false);
            auto keep = state;
            keep->subscribe([ex = ex ? ex : select(nullptr), fn, once](O x) {
                try {
                    ex->post([fn, x, once] {
                        if (!once->exchange(true)) {
                            (*fn)(x);
                        }
                    });
                } catch (...) {
                    if (!once->exchange(true)) {
                        (*fn)(O{{}, std::current_exception()});
                    }
                }
            });
        }
        /**
         * \lang english
         * @brief Forwards either outcome when no transformation is supplied.
         * \lang simp-chinese
         * @brief 未提供转换回调时透传原终态。
         */
        promise then(std::nullptr_t, std::nullptr_t = nullptr) const {
            return chain<T>([](promise next, O x) { next.state->finish(x); }, nullptr);
        }
        /**
         * \lang english
         * @brief Handles only the rejection branch.
         * \lang simp-chinese
         * @brief 仅处理拒绝分支。
         */
        template <class G>
            requires type_traits::properties::is_invocable_v<G &, std::exception_ptr>
        promise then(std::nullptr_t, G &&f) const {
            return catch_error(utility::forward<G>(f));
        }
        /**
         * \lang english
         * @brief Transforms successes and forwards failures.
         * \lang simp-chinese
         * @brief 转换成功值并透传失败。
         */
        template <class F>
            requires(!type_traits::type_relations::is_same_v<type_traits::other_trans::decay_t<F>, std::nullptr_t>)
        auto then(F &&f, std::nullptr_t) const {
            return then(utility::forward<F>(f));
        }
        /**
         * \lang english
         * @brief Schedules a transformation and adopts nested promises.
         * \lang simp-chinese
         * @brief 异步转换结果并展开嵌套的异步结果。
         */
        template <class F>
        auto then(F &&f, executor *ex = nullptr) const {
            return chain<implements::then_result_t<F, T>>(
                [fn = utility::forward<F>(f)](auto p, O x) mutable {
                    if (x.error) {
                        return p.fail(x.error);
                    }
                    p.invoke([&]() -> decltype(auto) {
                        if constexpr (type_traits::type_relations::is_void_v<T>) {
                            return utility::invoke(fn);
                        } else {
                            return utility::invoke(fn, *x.value);
                        }
                    });
                },
                ex);
        }
        /**
         * \lang english
         * @brief Schedules a transformation and adopts nested promises.
         * \lang simp-chinese
         * @brief 异步转换结果并展开嵌套的异步结果。
         */
        template <class F>
        auto then(F &&f, executor &ex) const {
            return then(utility::forward<F>(f), &ex);
        }
        /**
         * \lang english
         * @brief Schedules a transformation and adopts nested promises.
         * \lang simp-chinese
         * @brief 异步转换结果并展开嵌套的异步结果。
         */
        template <class F, class G>
            requires(type_traits::properties::is_invocable_v<G &, std::exception_ptr> &&
                     !type_traits::type_relations::is_same_v<type_traits::other_trans::decay_t<F>, std::nullptr_t>)
        auto then(F &&f, G &&g) const {
            return chain<implements::then_result_t<F, T>>(
                [fn = utility::forward<F>(f), bad = utility::forward<G>(g)](auto p, O x) mutable {
                    if (x.error) {
                        return p.invoke([&]() -> decltype(auto) { return utility::invoke(bad, x.error); });
                    }
                    p.invoke([&]() -> decltype(auto) {
                        if constexpr (type_traits::type_relations::is_void_v<T>) {
                            return utility::invoke(fn);
                        } else {
                            return utility::invoke(fn, *x.value);
                        }
                    });
                },
                nullptr);
        }
        /**
         * \lang english
         * @brief Recovers a rejection or forwards the original value.
         * \lang simp-chinese
         * @brief 恢复拒绝结果或透传成功值。
         */
        template <class F>
        promise catch_error(F &&f, executor *ex = nullptr) const {
            return chain<T>(
                [fn = utility::forward<F>(f)](promise p, O x) mutable {
                    if (!x.error) {
                        return p.state->finish(x);
                    }
                    p.invoke([&]() -> decltype(auto) { return utility::invoke(fn, x.error); });
                },
                ex);
        }
        /**
         * \lang english
         * @brief Recovers a rejection or forwards the original value.
         * \lang simp-chinese
         * @brief 恢复拒绝结果或透传成功值。
         */
        template <class F>
        promise catch_error(F &&f, executor &ex) const {
            return catch_error(utility::forward<F>(f), &ex);
        }
        /**
         * \lang english
         * @brief Waits for cleanup and propagates cleanup failures.
         * \lang simp-chinese
         * @brief 等待清理完成，清理失败时传递新异常。
         */
        template <class F>
        promise finally(F &&f, executor *ex = nullptr) const {
            return chain<T>(
                [fn = utility::forward<F>(f)](promise p, O x) mutable {
                    if constexpr (implements::is_promise<
                                      type_traits::other_trans::decay_t<type_traits::properties::invoke_result_t<F &>>>::value) {
                        auto inner = fn();
                        if (static_cast<const void *>(inner.state.get()) == p.state.get()) {
                            throw core::exceptions::logic::logic_error("promise cycle");
                        }
                        inner.observe([p, x](auto y) {
                            if (y.error) {
                                p.fail(y.error);
                            } else {
                                p.state->finish(x);
                            }
                        });
                    } else {
                        fn();
                        p.state->finish(x);
                    }
                },
                ex);
        }
        /**
         * \lang english
         * @brief Waits for cleanup and propagates cleanup failures.
         * \lang simp-chinese
         * @brief 等待清理完成，清理失败时传递新异常。
         */
        template <class F>
        promise finally(F &&f, executor &ex) const {
            return finally(utility::forward<F>(f), &ex);
        }
    };
}
namespace rainy::foundation::io {
    class io_context;
}
namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Posts work to a caller-owned I/O context.
     * \lang simp-chinese
     * @brief 将回调提交给调用者持有的 I/O 上下文。
     */
    class RAINY_TOOLKIT_API io_executor final : public executor {
        functional::delegate<void(move_only_delegate<void()>)> submit;

    public:
        /**
         * \lang english
         * @brief Posts work to a caller-owned I/O context.
         * \lang simp-chinese
         * @brief 将回调提交给调用者持有的 I/O 上下文。
         */
        template <class Context>
            requires type_traits::type_relations::is_same_v<Context, io::io_context>
        explicit io_executor(Context &ctx) :
            submit([ptr = &ctx](move_only_delegate<void()> cb) {
                ptr->get_executor().post(utility::move(cb), core::memory::allocator<unsigned char>{});
            }) {
        }
        /**
         * \lang english
         * @brief Enqueues a callback exactly once.
         * \lang simp-chinese
         * @brief 将回调加入队列一次。
         */
        void post(move_only_delegate<void()> cb) override {
            submit(utility::move(cb));
        }
    };
}
#endif
