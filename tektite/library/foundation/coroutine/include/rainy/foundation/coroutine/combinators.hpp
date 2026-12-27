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
#ifndef RAINY_FOUNDATION_COROUTINE_COMBINATORS_HPP
#define RAINY_FOUNDATION_COROUTINE_COMBINATORS_HPP
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/container/optional.hpp>
#include <rainy/foundation/coroutine/promise.hpp>
namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Stores one input's value or rejection.
     * \lang simp-chinese
     * @brief 保存单个输入的成功值或拒绝原因。
     */
    template <class T>
    struct settled_result {
        bool fulfilled;
        core::container::optional<implements::box<T>> value;
        std::exception_ptr error;
    };
    /**
     * \lang english
     * @brief Collects failures in input order.
     * \lang simp-chinese
     * @brief 按输入顺序收集拒绝原因。
     */
    struct aggregate_error : core::exceptions::exception {
        core::collections::vector<std::exception_ptr> errors;
        const char *what() const noexcept override {
            return "all inputs rejected";
        }
    };
    namespace implements {
        template <bool Settled, class T>
        auto extract(const outcome<T> &x) {
            if constexpr (Settled) {
                settled_result<T> r{!x.error, {}, x.error};
                if (x.value) {
                    r.value.emplace(*x.value);
                }
                return r;
            } else {
                return *x.value;
            }
        }
        template <bool Settled, class... T, size_t... I>
        auto gather(type_traits::helper::index_sequence<I...>, const promise<T> &...ps) {
            using R = core::container::tuple<decltype(extract<Settled>(outcome<T>{}))...>;
            if constexpr (!sizeof...(T)) {
                return promise<R>::resolve({});
            } else {
                struct group {
                    core::container::tuple<outcome<T>...> slots;
                    core::concurrency::atomic_size_t left{sizeof...(T)};
                };
                auto g = core::memory::make_shared<group>();
                auto [p, r, j] = promise<R>::make();
                (ps.observe([g, r, j](outcome<T> x) {
                    if (!Settled && x.error) {
                        return j(x.error);
                    }
                    core::container::get<I>(g->slots) = x;
                    if (--g->left == 0) {
                        try {
                            r(core::container::apply([](auto &...v) { return R{extract<Settled>(v)...}; }, g->slots));
                        } catch (...) {
                            j(std::current_exception());
                        }
                    }
                }),
                 ...);
                return p;
            }
        }
        template <bool Any, class T, size_t... I, class... P>
        auto first(type_traits::helper::index_sequence<I...>, const P &...ps) {
            struct group {
                std::exception_ptr errors[sizeof...(P)];
                core::concurrency::atomic_size_t left{sizeof...(P)};
            };
            auto g = core::memory::make_shared<group>();
            auto [p, r, j] = promise<T>::make();
            (ps.observe([g, r, j](outcome<T> x) {
                try {
                    if (!x.error) {
                        if constexpr (type_traits::type_relations::is_void_v<T>) {
                            r();
                        } else {
                            r(*x.value);
                        }
                    } else if constexpr (!Any) {
                        j(x.error);
                    } else {
                        g->errors[I] = x.error;
                        if (--g->left == 0) {
                            aggregate_error e;
                            for (auto &reason: g->errors) {
                                e.errors.push_back(reason);
                            }
                            j(std::make_exception_ptr(e));
                        }
                    }
                } catch (...) {
                    j(std::current_exception());
                }
            }),
             ...);
            return p;
        }
    }
    /**
     * \lang english
     * @brief Collects values in order or rejects on first failure.
     * \lang simp-chinese
     * @brief 按顺序收集成功值，首次失败即拒绝。
     */
    template <class... T>
    auto all(const promise<T> &...p) {
        return implements::gather<false>(type_traits::helper::index_sequence_for<T...>{}, p...);
    }
    /**
     * \lang english
     * @brief Collects every outcome in input order.
     * \lang simp-chinese
     * @brief 按输入顺序收集所有终态。
     */
    template <class... T>
    auto all_settled(const promise<T> &...p) {
        return implements::gather<true>(type_traits::helper::index_sequence_for<T...>{}, p...);
    }
    /**
     * \lang english
     * @brief Adopts the first outcome, staying pending for empty input.
     * \lang simp-chinese
     * @brief 采用首个终态，空输入保持待定。
     */
    template <class T, class... U>
    auto race(const promise<T> &p, const promise<U> &...rest) {
        return implements::first<false, T>(type_traits::helper::index_sequence_for<T, U...>{}, p, rest...);
    }
    /**
     * \lang english
     * @brief Adopts the first success or aggregates all failures.
     * \lang simp-chinese
     * @brief 采用首个成功值或聚合所有失败。
     */
    template <class T, class... U>
    auto any(const promise<T> &p, const promise<U> &...rest) {
        return implements::first<true, T>(type_traits::helper::index_sequence_for<T, U...>{}, p, rest...);
    }
    /**
     * \lang english
     * @brief Adopts the first outcome, staying pending for empty input.
     * \lang simp-chinese
     * @brief 采用首个终态，空输入保持待定。
     */
    inline auto race() {
        return promise<void>{};
    }
    /**
     * \lang english
     * @brief Adopts the first success or aggregates all failures.
     * \lang simp-chinese
     * @brief 采用首个成功值或聚合所有失败。
     */
    inline auto any() {
        return promise<void>::reject(std::make_exception_ptr(aggregate_error{}));
    }
}
#endif
