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
#ifndef RAINY_FOUNDATION_COROUTINE_IMPLEMENTS_SETTLE_STATE_HPP
#define RAINY_FOUNDATION_COROUTINE_IMPLEMENTS_SETTLE_STATE_HPP
#include <exception>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/core/functional/delegate.hpp>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/type_traits.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/coroutine/implements/callback.hpp>
#include <system_error>

namespace rainy::foundation::coroutine {
    template <typename Ty>
    class promise;

    /**
     * \lang english
     * @brief Identifies promise lifecycle errors.
     * \lang simp-chinese
     * @brief 标识异步结果的生命周期错误。
     */
    enum class promise_errc {
        already_settled = 1,
        no_executor,
        broken_chain
    };

    /**
     * \lang english
     * @brief Returns the promise error category.
     * \lang simp-chinese
     * @brief 返回异步结果错误类别。
     */
    RAINY_TOOLKIT_API rain_fn promise_category() noexcept -> const std::error_category &;

    /**
     * \lang english
     * @brief Converts a promise error to a system error code.
     * \lang simp-chinese
     * @brief 将异步错误转换为系统错误码。
     */
    RAINY_TOOLKIT_API rain_fn make_error_code(promise_errc) noexcept -> std::error_code;
}

namespace rainy::foundation::coroutine::implements {
    template <typename Ty>
    struct is_promise : type_traits::helper::false_type {
        using value_type = Ty;
    };

    template <typename Ty>
    struct is_promise<promise<Ty>> : type_traits::helper::true_type {
        using value_type = Ty;
    };

    template <typename Ty>
    using unwrap = typename is_promise<type_traits::other_trans::decay_t<Ty>>::value_type;

    template <typename Ty>
    using box = type_traits::other_trans::conditional_t<type_traits::type_relations::is_void_v<Ty>, utility::monostate, Ty>;

    template <typename Fx, typename Ty, typename Ty1 = void>
    struct result {};

    template <typename Fx, typename Ty>
    struct result<Fx, Ty, type_traits::other_trans::void_t<decltype(utility::declval<Fx &>()(utility::declval<const Ty &>()))>> {
        using type = type_traits::properties::invoke_result_t<Fx &, const Ty &>;
    };

    template <typename Fx>
    struct result<Fx, void, type_traits::other_trans::void_t<decltype(utility::declval<Fx &>()())>> {
        using type = type_traits::properties::invoke_result_t<Fx &>;
    };

    template <typename Fx, typename Ty>
    using then_result_t = unwrap<typename result<Fx, Ty>::type>;

    template <typename Ty>
    struct outcome {
        core::memory::shared_ptr<const box<Ty>> value;
        std::exception_ptr error;
    };

    template <typename Ty>
    struct node {
        concurrency::mutex lock;
        concurrency::condition_variable cv;
        outcome<Ty> data;
        bool ready = false, dispatching = false;
        callback_queue<move_only_delegate<void(outcome<Ty>)>> queue;

        rain_fn pump(concurrency::unique_lock<concurrency::mutex> &guard) -> void {
            if (!ready || dispatching) {
                return;
            }

            dispatching = true;
            while (!queue.empty()) {
                {
                    auto fn = queue.take();
                    guard.unlock();
                    try {
                        fn(data);
                    } catch (...) {
                        // A failed observer cannot change the settled result or block other subscribers.
                    }
                }

                guard.lock();
            }

            dispatching = false;
        }

        rain_fn subscribe(move_only_delegate<void(outcome<Ty>)> fn) -> void {
            concurrency::unique_lock guard(lock);

            queue.push_back(utility::move(fn));
            pump(guard);
        }

        rain_fn finish(outcome<Ty> x) -> void {
            concurrency::unique_lock guard(lock);
            if (ready) {
                return;
            }

            data = utility::move(x);
            ready = true;
            cv.notify_all();
            pump(guard);
        }
    };
}

#endif
