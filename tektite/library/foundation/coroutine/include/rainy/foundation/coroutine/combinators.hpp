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
    template <typename Ty>
    struct settled_result {
        bool fulfilled;
        core::container::optional<implements::box<Ty>> value;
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

        rain_fn what() const noexcept -> const char * override {
            return "all inputs rejected";
        }
    };
}

namespace rainy::foundation::coroutine::implements {
    template <bool Settled, typename Ty>
    using extract_result_t =
        type_traits::other_trans::conditional_t<Settled, settled_result<Ty>, type_traits::other_trans::decay_t<const box<Ty>>>;

    template <bool Settled, typename Ty>
    rain_fn extract(const outcome<Ty> &x) -> extract_result_t<Settled, Ty> {
        if constexpr (Settled) {
            settled_result<Ty> r{!x.error, {}, x.error};

            if (x.value) {
                r.value.emplace(*x.value);
            }

            return r;
        } else {
            return *x.value;
        }
    }

    template <bool Settled, typename... Ty>
    using gather_tuple_t = core::container::tuple<extract_result_t<Settled, Ty>...>;

    template <bool Settled, typename... Ty>
    using gathered_result_t = promise<gather_tuple_t<Settled, Ty...>>;

    template <bool Settled, typename... Ty, std::size_t... Indices>
    rain_fn gather(type_traits::helper::index_sequence<Indices...>, const promise<Ty> &...ps) -> gathered_result_t<Settled, Ty...> {
        using result_tuple = gather_tuple_t<Settled, Ty...>;

        if constexpr (!sizeof...(Ty)) {
            return promise<result_tuple>::resolve({});
        } else {
            struct group {
                core::container::tuple<outcome<Ty>...> slots;
                core::concurrency::atomic_size_t left{sizeof...(Ty)};
            };

            auto g = core::memory::make_shared<group>();
            auto [p, r, j] = promise<result_tuple>::make();
            (ps.observe([g, r, j](outcome<Ty> x) {
                if (!Settled && x.error) {
                    return j(x.error);
                }

                core::container::get<Indices>(g->slots) = x;

                if (--g->left == 0) {
                    try {
                        r(core::container::apply([](auto &...v) { return result_tuple{extract<Settled>(v)...}; }, g->slots));
                    } catch (...) {
                        j(std::current_exception());
                    }
                }
            }),
             ...);

            return p;
        }
    }

    template <bool Any, typename Ty, std::size_t... Indices, typename... Ty1>
    rain_fn first(type_traits::helper::index_sequence<Indices...>, const promise<Ty1> &...ps) -> promise<Ty> {
        struct group {
            std::exception_ptr errors[sizeof...(Ty1)];
            core::concurrency::atomic_size_t left{sizeof...(Ty1)};
        };

        auto g = core::memory::make_shared<group>();
        auto [p, r, j] = promise<Ty>::make();
        (ps.observe([g, r, j](outcome<Ty> x) {
            try {
                if (!x.error) {
                    if constexpr (type_traits::type_relations::is_void_v<Ty>) {
                        r();
                    } else {
                        r(*x.value);
                    }
                } else if constexpr (!Any) {
                    j(x.error);
                } else {
                    g->errors[Indices] = x.error;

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

namespace rainy::foundation::coroutine {
    /**
     * \lang english
     * @brief Collects values in order or rejects on first failure.
     * \lang simp-chinese
     * @brief 按顺序收集成功值，首次失败即拒绝。
     */
    template <typename... Ty>
    rain_fn all(const promise<Ty> &...p) -> implements::gathered_result_t<false, Ty...> {
        return implements::gather<false>(type_traits::helper::index_sequence_for<Ty...>{}, p...);
    }

    /**
     * \lang english
     * @brief Collects every outcome in input order.
     * \lang simp-chinese
     * @brief 按输入顺序收集所有终态。
     */
    template <typename... Ty>
    rain_fn all_settled(const promise<Ty> &...p) -> implements::gathered_result_t<true, Ty...> {
        return implements::gather<true>(type_traits::helper::index_sequence_for<Ty...>{}, p...);
    }

    /**
     * \lang english
     * @brief Adopts the first outcome, staying pending for empty input.
     * \lang simp-chinese
     * @brief 采用首个终态，空输入保持待定。
     */
    template <typename Ty, typename... Ty1>
    rain_fn race(const promise<Ty> &p, const promise<Ty1> &...rest) -> promise<Ty> {
        return implements::first<false, Ty>(type_traits::helper::index_sequence_for<Ty, Ty1...>{}, p, rest...);
    }

    /**
     * \lang english
     * @brief Adopts the first success or aggregates all failures.
     * \lang simp-chinese
     * @brief 采用首个成功值或聚合所有失败。
     */
    template <typename Ty, typename... Ty1>
    rain_fn any(const promise<Ty> &p, const promise<Ty1> &...rest) -> promise<Ty> {
        return implements::first<true, Ty>(type_traits::helper::index_sequence_for<Ty, Ty1...>{}, p, rest...);
    }

    /**
     * \lang english
     * @brief Adopts the first outcome, staying pending for empty input.
     * \lang simp-chinese
     * @brief 采用首个终态，空输入保持待定。
     */
    inline rain_fn race() -> promise<void> {
        return promise<void>{};
    }

    /**
     * \lang english
     * @brief Adopts the first success or aggregates all failures.
     * \lang simp-chinese
     * @brief 采用首个成功值或聚合所有失败。
     */
    inline rain_fn any() -> promise<void> {
        return promise<void>::reject(std::make_exception_ptr(aggregate_error{}));
    }
}

#endif
