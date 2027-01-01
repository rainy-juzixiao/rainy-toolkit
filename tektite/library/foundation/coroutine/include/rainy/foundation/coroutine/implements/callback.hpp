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
#ifndef RAINY_FOUNDATION_COROUTINE_IMPLEMENTS_CALLBACK_HPP
#define RAINY_FOUNDATION_COROUTINE_IMPLEMENTS_CALLBACK_HPP
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/functional/delegate.hpp>

namespace rainy::foundation::coroutine {
    using rainy::functional::move_only_delegate;
}

namespace rainy::foundation::coroutine::implements {
    // Keep the active batch separate so reentrant posts preserve FIFO order.
    template <typename Fx>
    class callback_queue {
    public:
        rain_fn empty() const noexcept -> bool {
            return cursor == active.size() && pending.empty();
        }

        rain_fn push_back(Fx fn) -> void {
            pending.emplace_back(utility::move(fn));
        }

        rain_fn take() -> Fx {
            if (cursor == active.size()) {
                active.clear();
                active.swap(pending);
                cursor = 0;
            }

            return utility::move(active[cursor++]);
        }

    private:
        core::collections::vector<Fx> pending, active;
        std::size_t cursor = 0;
    };
}

namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Schedules continuation callbacks.
     * \lang simp-chinese
     * @brief 调度续接回调。
     */
    class RAINY_TOOLKIT_API executor {
    public:
        virtual ~executor() = default;

        /**
         * \lang english
         * @brief Enqueues a callback exactly once.
         * \lang simp-chinese
         * @brief 将回调加入队列一次。
         */
        virtual rain_fn post(move_only_delegate<void()> callback) -> void = 0;
    };

    /**
     * \lang english
     * @brief Runs work immediately for explicit synchronous use.
     * \lang simp-chinese
     * @brief 仅在显式同步场景中立即执行回调。
     */
    RAINY_TOOLKIT_API rain_fn inline_executor() noexcept -> executor &;
}

#endif
