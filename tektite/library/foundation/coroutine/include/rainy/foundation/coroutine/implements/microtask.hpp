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
#ifndef RAINY_FOUNDATION_COROUTINE_IMPLEMENTS_MICROTASK_HPP
#define RAINY_FOUNDATION_COROUTINE_IMPLEMENTS_MICROTASK_HPP
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/foundation/coroutine/implements/callback.hpp>

namespace rainy::foundation::coroutine::implements {
    struct queue;

    RAINY_TOOLKIT_API rain_fn current() -> core::memory::shared_ptr<executor>;
}

namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Targets the queue of the constructing thread.
     * \lang simp-chinese
     * @brief 绑定构造线程的微任务队列。
     */
    class RAINY_TOOLKIT_API microtask_executor final : public executor {
    public:
        /**
         * \lang english
         * @brief Targets the queue of the constructing thread.
         * \lang simp-chinese
         * @brief 绑定构造线程的微任务队列。
         */
        microtask_executor();

        /**
         * \lang english
         * @brief Enqueues a callback exactly once.
         * \lang simp-chinese
         * @brief 将回调加入队列一次。
         */
        rain_fn post(move_only_delegate<void()> cb) -> void override;

        /**
         * \lang english
         * @brief Checks this thread for queued work.
         * \lang simp-chinese
         * @brief 检查当前线程是否有待执行任务。
         */
        static rain_fn has_pending() -> bool;

        /**
         * \lang english
         * @brief Drains this thread's queue and returns the count.
         * \lang simp-chinese
         * @brief 排空当前线程队列并返回执行数量。
         */
        static rain_fn drain_current_thread() -> std::size_t;

    private:
        core::memory::shared_ptr<implements::queue> q;
    };

    /**
     * \lang english
     * @brief Runs all pending microtasks on the calling thread.
     * \lang simp-chinese
     * @brief 执行调用线程的全部待处理微任务。
     */
    inline rain_fn flush() -> std::size_t {
        return microtask_executor::drain_current_thread();
    }
}

#endif
