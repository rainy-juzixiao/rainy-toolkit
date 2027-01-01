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
#include <rainy/core/functional/delegate.hpp>
#include <rainy/core/memory/allocator.hpp>
#include <rainy/foundation/coroutine/implements/microtask.hpp>
#include <rainy/foundation/coroutine/implements/settle_state.hpp>

namespace rainy::foundation::coroutine::implements {
    template <typename Ty>
    using promise_endpoints_t = core::container::tuple<
        promise<Ty>,
        type_traits::other_trans::conditional_t<type_traits::type_relations::is_void_v<Ty>, functional::delegate<void()>,
                                                functional::delegate<void(box<Ty>)>>,
        functional::delegate<void(std::exception_ptr)>>;
}

namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Shared single-settlement result with asynchronous continuations.
     * \lang simp-chinese
     * @brief 可共享且只结算一次的异步结果。
     */
    template <typename Ty>
    class promise {
    public:
        using value_type = Ty;
        using allocator_type = core::memory::allocator<unsigned char>;
        /**
         * \lang english
         * @brief Returns the pending result, resolver and rejecter.
         * \lang simp-chinese
         * @brief 返回待定结果、兑现函数和拒绝函数。
         */
        static rain_fn make() -> implements::promise_endpoints_t<Ty> {
            promise p;
            auto owner = core::memory::make_shared<producer>();
            owner->target = p.state;
            reject_handler bad = [owner, p](auto e) { p.fail(e); };

            if constexpr (type_traits::type_relations::is_void_v<Ty>) {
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
        static rain_fn resolve(implements::box<Ty> v = {}) -> promise {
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
        static rain_fn reject(std::exception_ptr e) -> promise {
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
        static rain_fn rejected(std::error_code e) -> promise {
            return reject(std::make_exception_ptr(core::exceptions::runtime::system_error(e)));
        }

        /**
         * \lang english
         * @brief Checks whether settlement is outstanding.
         * \lang simp-chinese
         * @brief 检查是否仍在等待结算。
         */
        rain_fn is_pending() const noexcept -> bool {
            concurrency::lock_guard g(state->lock);
            return !state->ready;
        }

        /**
         * \lang english
         * @brief Checks for successful completion.
         * \lang simp-chinese
         * @brief 检查是否已成功兑现。
         */
        rain_fn is_fulfilled() const noexcept -> bool {
            concurrency::lock_guard g(state->lock);
            return bool(state->data.value);
        }

        /**
         * \lang english
         * @brief Checks for exceptional completion.
         * \lang simp-chinese
         * @brief 检查是否已被拒绝。
         */
        rain_fn is_rejected() const noexcept -> bool {
            concurrency::lock_guard g(state->lock);
            return bool(state->data.error);
        }

        /**
         * \lang english
         * @brief Blocks without draining the event queue.
         * \lang simp-chinese
         * @brief 阻塞等待，不驱动事件队列。
         */
        rain_fn wait() const -> void {
            concurrency::unique_lock g(state->lock);
            state->cv.wait(g, [this] { return state->ready; });
        }

        /**
         * \lang english
         * @brief Waits and returns the value or rethrows the rejection.
         * \lang simp-chinese
         * @brief 等待并返回结果，若失败则重新抛出异常。
         */
        rain_fn get() const -> Ty {
            wait();

            if (auto e = state->data.error) {
                std::rethrow_exception(e);
            }

            if constexpr (!type_traits::type_relations::is_void_v<Ty>) {
                return *state->data.value;
            }
        }

        /**
         * \lang english
         * @brief Schedules one observer for either terminal state.
         * \lang simp-chinese
         * @brief 为两种终态注册一次性观察者。
         */
        template <typename Fx>
        rain_fn observe(Fx &&f, core::memory::shared_ptr<executor> ex = {}) const -> void {
            auto fn = core::memory::make_shared<type_traits::other_trans::decay_t<Fx>>(utility::forward<Fx>(f));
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
        rain_fn then(std::nullptr_t, std::nullptr_t = nullptr) const -> promise {
            return chain<Ty>([](promise next, O x) { next.state->finish(x); }, nullptr);
        }

        /**
         * \lang english
         * @brief Handles only the rejection branch.
         * \lang simp-chinese
         * @brief 仅处理拒绝分支。
         */
        template <typename Fx>
            requires type_traits::properties::is_invocable_v<Fx &, std::exception_ptr>
        rain_fn then(std::nullptr_t, Fx &&f) const -> promise {
            return catch_error(utility::forward<Fx>(f));
        }

        /**
         * \lang english
         * @brief Transforms successes and forwards failures.
         * \lang simp-chinese
         * @brief 转换成功值并透传失败。
         */
        template <typename Fx>
            requires(!type_traits::type_relations::is_same_v<type_traits::other_trans::decay_t<Fx>, std::nullptr_t>)
        rain_fn then(Fx &&f, std::nullptr_t) const -> promise<implements::then_result_t<Fx, Ty>> {
            return then(utility::forward<Fx>(f));
        }

        /**
         * \lang english
         * @brief Schedules a transformation and adopts nested promises.
         * \lang simp-chinese
         * @brief 异步转换结果并展开嵌套的异步结果。
         */
        template <typename Fx>
        rain_fn then(Fx &&f, executor *ex = nullptr) const -> promise<implements::then_result_t<Fx, Ty>> {
            return chain<implements::then_result_t<Fx, Ty>>(
                [fn = utility::forward<Fx>(f)](auto p, O x) mutable {
                    if (x.error) {
                        return p.fail(x.error);
                    }

                    p.invoke([&]() -> decltype(auto) {
                        if constexpr (type_traits::type_relations::is_void_v<Ty>) {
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
        template <typename Fx>
        rain_fn then(Fx &&f, executor &ex) const -> promise<implements::then_result_t<Fx, Ty>> {
            return then(utility::forward<Fx>(f), &ex);
        }

        /**
         * \lang english
         * @brief Schedules a transformation and adopts nested promises.
         * \lang simp-chinese
         * @brief 异步转换结果并展开嵌套的异步结果。
         */
        template <typename Fx1, typename Fx2>
            requires(type_traits::properties::is_invocable_v<Fx2 &, std::exception_ptr> &&
                     !type_traits::type_relations::is_same_v<type_traits::other_trans::decay_t<Fx1>, std::nullptr_t>)
        rain_fn then(Fx1 &&f, Fx2 &&g) const -> promise<implements::then_result_t<Fx1, Ty>> {
            return chain<implements::then_result_t<Fx1, Ty>>(
                [fn = utility::forward<Fx1>(f), bad = utility::forward<Fx2>(g)](auto p, O x) mutable {
                    if (x.error) {
                        return p.invoke([&]() -> decltype(auto) { return utility::invoke(bad, x.error); });
                    }

                    p.invoke([&]() -> decltype(auto) {
                        if constexpr (type_traits::type_relations::is_void_v<Ty>) {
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
        template <typename Fx>
        rain_fn catch_error(Fx &&f, executor *ex = nullptr) const -> promise {
            return chain<Ty>(
                [fn = utility::forward<Fx>(f)](promise p, O x) mutable {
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
        template <typename Fx>
        rain_fn catch_error(Fx &&f, executor &ex) const -> promise {
            return catch_error(utility::forward<Fx>(f), &ex);
        }

        /**
         * \lang english
         * @brief Waits for cleanup and propagates cleanup failures.
         * \lang simp-chinese
         * @brief 等待清理完成，清理失败时传递新异常。
         */
        template <typename Fx>
        rain_fn finally(Fx &&f, executor *ex = nullptr) const -> promise {
            return chain<Ty>(
                [fn = utility::forward<Fx>(f)](promise p, O x) mutable {
                    if constexpr (implements::is_promise<
                                      type_traits::other_trans::decay_t<type_traits::properties::invoke_result_t<Fx &>>>::value) {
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
        template <typename Fx>
        rain_fn finally(Fx &&f, executor &ex) const -> promise {
            return finally(utility::forward<Fx>(f), &ex);
        }

    private:
        using V = implements::box<Ty>;

        using O = implements::outcome<Ty>;

        using reject_handler = functional::delegate<void(std::exception_ptr)>;

        core::memory::shared_ptr<implements::node<Ty>> state = core::memory::make_shared<implements::node<Ty>>();

        template <typename Ty1>
        friend class promise;

        struct producer {
            core::memory::shared_ptr<implements::node<Ty>> target;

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

        core::memory::shared_ptr<executor> inherited;

        rain_fn fail(std::exception_ptr e) const -> void {
            state->finish({{}, e ? e : std::make_exception_ptr(core::exceptions::logic::logic_error("empty rejection"))});
        }

        rain_fn put(V v = {}) const -> void {
            try {
                state->finish({core::memory::make_shared<V>(utility::move(v)), {}});
            } catch (...) {
                fail(std::current_exception());
            }
        }

        rain_fn select(executor *ex) const -> core::memory::shared_ptr<executor> {
            if (ex) {
                return {ex, [](executor *) {}};
            }

            return inherited ? inherited : implements::current();
        }

        template <typename Fx>
        rain_fn invoke(Fx &&f) const -> void {
            using R = type_traits::properties::invoke_result_t<Fx>;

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

        template <typename Ty1, typename Fx>
        rain_fn chain(Fx &&fn, executor *ex) const -> promise<Ty1> {
            promise<Ty1> next;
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
    public:
        /**
         * \lang english
         * @brief Posts work to a caller-owned I/O context.
         * \lang simp-chinese
         * @brief 将回调提交给调用者持有的 I/O 上下文。
         */
        template <typename Ty>
            requires type_traits::type_relations::is_same_v<Ty, io::io_context>
        explicit io_executor(Ty &ctx) :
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
        rain_fn post(move_only_delegate<void()> cb) -> void override {
            submit(utility::move(cb));
        }

    private:
        functional::delegate<void(move_only_delegate<void()>)> submit;
    };
}

#endif
