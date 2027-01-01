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
/**
 * \lang english
 * @file bind.hpp
 *
 * \lang simp-chinese
 * @brief 可调用对象绑定库
 */
#ifndef RAINY_CORE_FUNCTIONAL_BIND_HPP
#define RAINY_CORE_FUNCTIONAL_BIND_HPP
#include <rainy/core/container/compressed_pair.hpp>
#include <rainy/core/container/tuple.hpp>
#include <rainy/core/platform.hpp>
#include <rainy/core/type_traits.hpp>

namespace rainy::functional {
    template <typename Fx, typename... BoundArgs>
    class binder;
}

namespace rainy::functional::implements {
    template <std::size_t Number>
    struct placeholder_t {};

    template <typename Ty>
    struct is_binder : type_traits::helper::false_type {};

    template <typename Fx, typename... Args>
    struct is_binder<binder<Fx, Args...>> : type_traits::helper::true_type {};

    template <typename Ty>
    inline constexpr bool is_binder_v = is_binder<type_traits::other_trans::decay_t<Ty>>::value;

    template <typename Ty, typename = void>
    struct binder_arg {
        template <typename UTy, typename CallTuple>
        static constexpr decltype(auto) adjust(UTy &&v, CallTuple &) noexcept {
            return utility::forward<Ty>(v);
        }
    };

    template <std::size_t ArgNumber>
    struct binder_arg<placeholder_t<ArgNumber>> {
        template <typename CallTuple>
        static constexpr decltype(auto) adjust(implements::placeholder_t<ArgNumber>, CallTuple &call_args) noexcept {
            return call_args.template get<ArgNumber - 1>();
        }
    };

    template <typename Ty>
    struct binder_arg<Ty, type_traits::other_trans::enable_if_t<is_binder_v<Ty>>> {
        template <typename Binder, typename CallTuple, std::size_t... I>
        static constexpr decltype(auto) apply_binder(Binder &&binder_obj, CallTuple &call_args,
                                                     type_traits::helper::index_sequence<I...>) noexcept {
            return utility::forward<Binder>(binder_obj)(call_args.template get<I>()...);
        }

        template <typename UTy, typename CallTuple>
        static constexpr decltype(auto) adjust(UTy &&binder_obj, CallTuple &call_args) {
            return apply_binder(
                utility::forward<UTy>(binder_obj), call_args,
                type_traits::helper::make_index_sequence<std::tuple_size_v<type_traits::modifers::remove_reference_t<CallTuple>>>{});
        }
    };

    template <typename Fx, typename BoundTuple, typename CallTuple, std::size_t... I>
    constexpr rain_fn call_binder_impl(Fx &f, BoundTuple &bound, CallTuple &&call, type_traits::helper::index_sequence<I...>) noexcept(
        noexcept(utility::invoke(
            utility::declval<Fx &>(),
            binder_arg<type_traits::modifers::remove_cvref_t<decltype(utility::declval<BoundTuple &>().template get<I>())>>::adjust(
                utility::declval<BoundTuple &>().template get<I>(), utility::declval<CallTuple &>())...))) -> decltype(auto) {
        return utility::invoke(f, binder_arg<type_traits::modifers::remove_cvref_t<decltype(bound.template get<I>())>>::adjust(
                                      bound.template get<I>(), call)...);
    }

#if RAINY_HAS_CXX20
    template <typename Fx, typename BoundTuple, typename CallTuple, typename IndexSeq>
    concept can_call_binder = requires(Fx &f, BoundTuple &bound, CallTuple &&call, IndexSeq seq) {
        { call_binder_impl(f, bound, utility::forward<CallTuple>(call), seq) };
    };
#else
    template <typename Fx, typename BoundTuple, typename CallTuple, typename IndexSeq, typename = void>
    RAINY_CONSTEXPR_BOOL can_call_binder = false;

    template <typename Fx, typename BoundTuple, typename CallTuple, typename IndexSeq>
    RAINY_CONSTEXPR_BOOL
        can_call_binder<Fx, BoundTuple, CallTuple, IndexSeq,
                        type_traits::other_trans::void_t<decltype(call_binder_impl(
                            utility::declval<Fx &>(), utility::declval<BoundTuple &>(),
                            utility::forward<CallTuple>(utility::declval<CallTuple &&>()), utility::declval<IndexSeq>()))>> = true;
#endif
    template <typename Fx, typename BoundTuple, typename CallTuple, typename IndexSeq>
    RAINY_CONSTEXPR_BOOL is_nothrow_invocable_of_call_binder =
        noexcept(call_binder_impl(utility::declval<Fx &>(), utility::declval<BoundTuple &>(),
                                  utility::forward<CallTuple>(utility::declval<CallTuple &&>()), utility::declval<IndexSeq>()));
}

namespace rainy::functional::placeholders {
    /**
     * \lang english
     * @brief Placeholder objects for binding arguments.
     *
     *  \lang simp-chinese
     * @brief 用于绑定参数的占位符对象 _{N}。
     *
     * \scope Name [placeholders]
     * \scope Var [N=1]
     */
    inline constexpr implements::placeholder_t<1> _1{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=2
     */
    inline constexpr implements::placeholder_t<2> _2{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=3
     */
    inline constexpr implements::placeholder_t<3> _3{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=4
     */
    inline constexpr implements::placeholder_t<4> _4{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=5
     */
    inline constexpr implements::placeholder_t<5> _5{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=6
     */
    inline constexpr implements::placeholder_t<6> _6{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=7
     */
    inline constexpr implements::placeholder_t<7> _7{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=8
     */
    inline constexpr implements::placeholder_t<8> _8{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=9
     */
    inline constexpr implements::placeholder_t<9> _9{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=10
     */
    inline constexpr implements::placeholder_t<10> _10{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=11
     */
    inline constexpr implements::placeholder_t<11> _11{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=12
     */
    inline constexpr implements::placeholder_t<12> _12{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=13
     */
    inline constexpr implements::placeholder_t<13> _13{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=14
     */
    inline constexpr implements::placeholder_t<14> _14{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=15
     */
    inline constexpr implements::placeholder_t<15> _15{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=16
     */
    inline constexpr implements::placeholder_t<16> _16{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=17
     */
    inline constexpr implements::placeholder_t<17> _17{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=18
     */
    inline constexpr implements::placeholder_t<18> _18{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=19
     */
    inline constexpr implements::placeholder_t<19> _19{};

    /**
     * \forscope [placeholders]
     * \forscope Var N=20
     */
    inline constexpr implements::placeholder_t<20> _20{};
}

namespace rainy::functional {
    /**
     * \lang english
     * @brief A callable object that binds a function with a set of arguments.
     *
     *  Bound arguments may be values or placeholders; placeholders are replaced
     *  by the corresponding arguments of the eventual call.
     *
     * @tparam Fx The type of the bound function.
     * @tparam BoundArgs The types of the bound arguments.
     *
     * \lang simp-chinese
     * @brief 将函数与一组参数绑定在一起的可调用对象。
     *
     *  绑定的参数可以是值或占位符；占位符会被最终调用中对应的参数替换。
     *
     * @tparam Fx 被绑定函数的类型。
     * @tparam BoundArgs 被绑定参数的类型。
     */
    template <typename Fx, typename... BoundArgs>
    class binder {
    public:
        using impl_bound_seq = type_traits::helper::index_sequence_for<BoundArgs...>;

        using func_type = Fx;
        using bound_args = container::tuple<type_traits::other_trans::decay_t<BoundArgs>...>;

        /**
         * \lang english
         * @brief Constructs a binder from a function and its bound arguments.
         * @param func The function to bind.
         * @param args The arguments to bind.
         *
         * \lang simp-chinese
         * @brief 从函数及其绑定参数构造binder。
         * @param func 要绑定的函数。
         * @param args 要绑定的参数。
         */
        constexpr binder(Fx func, BoundArgs... args) : pair{func, container::make_tuple(args...)} {
        }

        /**
         * \lang english
         * @brief Copy constructor.
         *
         * \lang simp-chinese
         * @brief 拷贝构造函数。
         */
        constexpr binder(const binder &) = default;
        /**
         * \lang english
         * @brief Move constructor.
         *
         * \lang simp-chinese
         * @brief 移动构造函数。
         */
        constexpr binder(binder &&) = default;

        /**
         * \lang english
         * @brief Copy assignment operator.
         *
         * \lang simp-chinese
         * @brief 拷贝赋值运算符。
         */
        constexpr binder &operator=(const binder &) = default;
        /**
         * \lang english
         * @brief Move assignment operator.
         *
         * \lang simp-chinese
         * @brief 移动赋值运算符。
         */
        constexpr binder &operator=(binder &&) = default;

        /**
         * \lang english
         * @brief Invokes the bound function, substituting placeholders with the call arguments.
         *
         * @tparam CallArgs The types of the arguments supplied to the call.
         * @param args The arguments supplied to the call.
         * @return The result of invoking the bound function.
         *
         * \lang simp-chinese
         * @brief 调用绑定的函数，将占位符替换为调用参数。
         *
         * @tparam CallArgs 调用时提供的参数类型。
         * @param args 调用时提供的参数。
         * @return 调用绑定函数的结果。
         */
#if RAINY_HAS_CXX20
        template <typename... CallArgs>
            requires implements::can_call_binder<func_type, bound_args, container::tuple<CallArgs...>, impl_bound_seq>
        constexpr decltype(auto) operator()(CallArgs &&...args) noexcept(
            implements::is_nothrow_invocable_of_call_binder<func_type, bound_args, container::tuple<CallArgs...>, impl_bound_seq>) {
            auto &func = pair.get_first();
            auto &bound = pair.get_second();
            return implements::call_binder_impl(func, bound, container::forward_as_tuple(utility::forward<CallArgs>(args)...),
                                                impl_bound_seq{});
        }
#else
        template <typename... CallArgs,
                  type_traits::other_trans::enable_if_t<
                      implements::can_call_binder<func_type, bound_args, container::tuple<CallArgs...>, impl_bound_seq>, int> = 0>
        constexpr decltype(auto) operator()(CallArgs &&...args) noexcept(
            implements::is_nothrow_invocable_of_call_binder<func_type, bound_args, container::tuple<CallArgs...>, impl_bound_seq>) {
            auto &func = pair.get_first();
            auto &bound = pair.get_second();
            return implements::call_binder_impl(func, bound, container::forward_as_tuple(utility::forward<CallArgs>(args)...),
                                                impl_bound_seq{});
        }
#endif

    private:
        container::compressed_pair<Fx, container::tuple<type_traits::other_trans::decay_t<BoundArgs>...>> pair;
    };

    /**
     * \lang english
     * @brief Deduces the binder type from a function and its bound arguments.
     *
     * \lang simp-chinese
     * @brief 从函数及其绑定参数推导binder类型。
     */
    template <typename Fx, typename... Args>
    binder(Fx, Args...) -> binder<Fx, Args...>;

    /**
     * \lang english
     * @brief Binds a function with one or more arguments.
     * @tparam Fx The type of the function, deduced from the argument.
     * @tparam Args The types of the arguments to bind.
     * @param fx The target function to bind.
     * @param args The arguments to bind.
     * @return A function object that invokes the bound expression.
     *
     * \lang simp-chinese
     * @brief 将函数和多个参数进行绑定
     * @tparam Fx 由参数推导，函数的类型
     * @tparam Args 要绑定的参数的类型
     * @param fx 要绑定的目标函数
     * @param args 要绑定的参数
     * @return 返回一个函数对象用于调用绑定的表达式
     */
    template <typename Fx, typename... Args>
    rain_fn bind(Fx fx, Args &&...args) -> binder<Fx, Args...> {
        return binder<Fx, Args...>(fx, args...);
    }
}

namespace rainy::functional::implements {
    template <typename Fx, typename BoundTuple, std::size_t... I, typename... Args>
    constexpr rain_fn call_front_binder_impl(
        Fx &f, BoundTuple &bound, type_traits::helper::index_sequence<I...>,
        Args &&...args) noexcept(noexcept(utility::invoke(utility::declval<Fx &>(),
                                                          utility::declval<BoundTuple &>().template get<I>()...,
                                                          utility::declval<Args>()...))) -> decltype(auto) {
        return utility::invoke(f, bound.template get<I>()..., utility::forward<Args>(args)...);
    }

    template <typename Fx, typename BoundTuple, typename IndexSeq, typename TypeList, typename = void>
    RAINY_CONSTEXPR_BOOL can_call_front_binder = false;

    template <typename Fx, typename BoundTuple, typename IndexSeq, typename... Args>
    RAINY_CONSTEXPR_BOOL can_call_front_binder<
        Fx, BoundTuple, IndexSeq, type_traits::other_trans::type_list<Args...>,
        type_traits::other_trans::void_t<decltype(call_front_binder_impl(
            utility::declval<Fx &>(), utility::declval<BoundTuple &>(), utility::declval<IndexSeq>(), utility::declval<Args>()...))>> =
        true;

    template <typename Fx, typename BoundTuple, typename IndexSeq, typename... Args>
    RAINY_CONSTEXPR_BOOL is_nothrow_invocable_of_call_front_binder = noexcept(call_front_binder_impl(
        utility::declval<Fx &>(), utility::declval<BoundTuple &>(), utility::declval<IndexSeq>(), utility::declval<Args>()...));
}

namespace rainy::functional {
    /**
     * \lang english
     * @brief A callable object that binds a set of leading arguments to a function.
     *
     *  When invoked, the bound arguments are passed first, followed by the
     *  arguments of the eventual call.
     *
     * @tparam Fx The type of the bound function.
     * @tparam BoundArgs The types of the bound leading arguments.
     *
     * \lang simp-chinese
     * @brief 将一组前置参数与函数绑定在一起的可调用对象。
     *
     *  调用时，绑定的参数会先被传入，随后才是最终调用时提供的参数。
     *
     * @tparam Fx 被绑定函数的类型。
     * @tparam BoundArgs 被绑定的前置参数类型。
     */
    template <typename Fx, typename... BoundArgs>
    class binder_front {
    public:
        using impl_bound_seq = type_traits::helper::index_sequence_for<BoundArgs...>;

        using func_type = Fx;
        using bound_args = container::tuple<type_traits::other_trans::decay_t<BoundArgs>...>;

        /**
         * \lang english
         * @brief Constructs a binder_front from a function and its bound leading arguments.
         * @param f The function to bind.
         * @param bound_args The leading arguments to bind.
         *
         * \lang simp-chinese
         * @brief 从函数及其绑定的前置参数构造binder_front。
         * @param f 要绑定的函数。
         * @param bound_args 要绑定的前置参数。
         */
        template <typename Fx2, typename... BoundArgs2>
        constexpr binder_front(Fx2 &&f, BoundArgs2 &&...bound_args) :
            pair(utility::forward<Fx2>(f), container::make_tuple(utility::forward<BoundArgs2>(bound_args)...)) {
        }

        /**
         * \lang english
         * @brief Invokes the bound function with the bound leading arguments followed by the call arguments.
         *
         * @tparam Args The types of the arguments supplied to the call.
         * @param args The arguments supplied to the call.
         * @return The result of invoking the bound function.
         *
         * \lang simp-chinese
         * @brief 以绑定的前置参数及随后的调用参数调用绑定的函数。
         *
         * @tparam Args 调用时提供的参数类型。
         * @param args 调用时提供的参数。
         * @return 调用绑定函数的结果。
         */
        template <typename... Args,
                  type_traits::other_trans::enable_if_t<
                      implements::can_call_front_binder<Fx, bound_args, impl_bound_seq, type_traits::other_trans::type_list<Args...>>,
                      int> = 0>
        constexpr auto operator()(Args &&...args) & noexcept(
            implements::is_nothrow_invocable_of_call_front_binder<Fx, bound_args, impl_bound_seq, Args...>) -> decltype(auto) {
            return implements::call_front_binder_impl(pair.get_first(), pair.get_second(), impl_bound_seq{},
                                                      utility::forward<Args>(args)...);
        }

    private:
        container::compressed_pair<Fx, bound_args> pair;
    };

    /**
     * \lang english
     * @brief Deduces the binder_front type from a function and its bound leading arguments.
     *
     * \lang simp-chinese
     * @brief 从函数及其绑定的前置参数推导binder_front类型。
     */
    template <typename Fx, typename... BoundArgs>
    binder_front(Fx, BoundArgs...) -> binder_front<Fx, BoundArgs...>;

    /**
     * \lang english
     * @brief Binds a set of leading arguments to a function.
     *
     * @tparam Fx The type of the function, deduced from the argument.
     * @tparam Args The types of the leading arguments to bind.
     * @param f The target function to bind.
     * @param args The leading arguments to bind.
     * @return A function object that passes the bound arguments first, followed by the call arguments.
     *
     * \lang simp-chinese
     * @brief 将一组前置参数绑定到函数上。
     *
     * @tparam Fx 函数的类型，由参数推导。
     * @tparam Args 要绑定的前置参数类型。
     * @param f 要绑定的目标函数。
     * @param args 要绑定的前置参数。
     * @return 一个函数对象，先传入绑定参数，再传入调用参数。
     */
    template <typename Fx, typename... Args>
    constexpr rain_fn bind_front(Fx &&f, Args &&...args) -> binder_front<Fx, Args...> {
        return binder_front<Fx, Args...>(utility::forward<Fx>(f), utility::forward<Args>(args)...);
    }
}

#endif
