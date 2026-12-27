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
    namespace implements {
        // Keep the active batch separate so reentrant posts preserve FIFO order.
        template <class Callback>
        class callback_queue {
            core::collections::vector<Callback> pending, active;
            std::size_t cursor = 0;

        public:
            bool empty() const noexcept {
                return cursor == active.size() && pending.empty();
            }
            void push_back(Callback fn) {
                pending.emplace_back(utility::move(fn));
            }
            Callback take() {
                if (cursor == active.size()) {
                    active.clear();
                    active.swap(pending);
                    cursor = 0;
                }
                return utility::move(active[cursor++]);
            }
        };
    }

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
        virtual void post(move_only_delegate<void()> callback) = 0;
    };
    /**
     * \lang english
     * @brief Runs work immediately for explicit synchronous use.
     * \lang simp-chinese
     * @brief 仅在显式同步场景中立即执行回调。
     */
    RAINY_TOOLKIT_API executor &inline_executor() noexcept;
}
#endif
