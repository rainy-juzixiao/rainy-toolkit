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
#ifndef RAINY_FOUNDATION_COROUTINE_ADAPT_HPP
#define RAINY_FOUNDATION_COROUTINE_ADAPT_HPP
#include <rainy/foundation/concurrency/future.hpp>
#include <rainy/foundation/coroutine/promise.hpp>
namespace rainy::foundation::coroutine {
    namespace implements {
        template <class T, class Source>
        promise<T> adapt(Source source) {
            auto [p, r, j] = promise<T>::make();
            try {
                source
                    .then([r](auto &&...args) {
                        r(utility::forward<decltype(args)>(args)...);
                        return 0;
                    })
                    .catch_error([j](std::exception_ptr e) {
                        j(e);
                        return 0;
                    });
            } catch (...) {
                j(std::current_exception());
            }
            return p;
        }
    }
    /**
     * \lang english
     * @brief Observes a legacy future without adding a timeout.
     * \lang simp-chinese
     * @brief 单向适配旧版异步结果，不引入超时。
     */
    template <class T>
    promise<T> from_monad_future(concurrency::monad_future<T> &&source) {
        return implements::adapt<T>(utility::move(source));
    }
    /**
     * \lang english
     * @brief Observes a legacy future without adding a timeout.
     * \lang simp-chinese
     * @brief 单向适配旧版异步结果，不引入超时。
     */
    template <class T>
    promise<T> from_monad_future(concurrency::shared_monad_future<T> source) {
        return implements::adapt<T>(utility::move(source));
    }
}
#endif
