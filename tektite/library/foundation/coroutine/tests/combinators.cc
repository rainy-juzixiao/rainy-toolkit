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
#include <catch2/catch_test_macros.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/coroutine/combinators.hpp>

using namespace rainy::foundation::coroutine;

TEST_CASE("coroutine all preserves by-value deduction for const inputs") {
    using single_result = promise<rainy::core::container::tuple<int>>;
    using mixed_result = promise<rainy::core::container::tuple<int, rainy::utility::monostate>>;
    const auto input = promise<const int>::reject(std::make_exception_ptr(42));
    static_assert(rainy::type_traits::type_relations::is_same_v<decltype(all(input)), single_result>);
    static_assert(rainy::type_traits::type_relations::is_same_v<decltype(all(input, promise<void>::resolve())), mixed_result>);

    single_result single = all(input);
    mixed_result mixed = all(input, promise<void>::resolve());
    flush();

    REQUIRE(single.is_rejected());
    REQUIRE(mixed.is_rejected());
    CHECK_THROWS_AS(single.get(), int);
    CHECK_THROWS_AS(mixed.get(), int);
}

TEST_CASE("coroutine combinator boundaries") {
    CHECK(all().is_fulfilled());
    CHECK(all_settled().is_fulfilled());
    CHECK(race().is_pending());
    CHECK(any().is_rejected());
    auto a = promise<int>::resolve(1), b = promise<int>::reject(std::make_exception_ptr(2));
    auto x = all(a, promise<void>::resolve(), a);
    auto y = all_settled(a, b);
    auto z = all(a, b);
    auto f = race(b, a);
    auto w = race(a, b);
    auto v = any(b, b);
    auto u = any(b, a);
    auto s = all(a);
    auto t = any(a);
    auto h = race(a);
    auto k = all_settled(b);

    flush();

    CHECK(rainy::core::container::get<0>(x.get()) == 1);
    CHECK_FALSE(rainy::core::container::get<1>(y.get()).fulfilled);
    CHECK(z.is_rejected());
    CHECK(f.is_rejected());
    CHECK(w.get() == 1);
    CHECK_THROWS_AS(v.get(), aggregate_error);
    CHECK(u.get() == 1);
    CHECK(s.is_fulfilled());
    CHECK(t.get() == 1);
    CHECK(h.get() == 1);
    CHECK(k.is_fulfilled());
}

TEST_CASE("coroutine combinators retain order and reject early") {
    auto [a, first, reject] = promise<int>::make();
    auto [b, second, fail] = promise<int>::make();
    auto values = all(a, b);
    auto winner = race(a, b);
    auto mixed = all_settled(a, b);
    auto error = promise<int>::reject(std::make_exception_ptr(1));
    auto early = all(error, a);
    auto any_value = any(error, b, a);
    auto errors = any(error, error, error);

    second(20);
    flush();

    REQUIRE(early.is_rejected());
    REQUIRE(values.is_pending());
    REQUIRE(winner.get() == 20);

    first(10);
    flush();

    CHECK(values.get() == rainy::core::container::make_tuple(10, 20));
    CHECK(any_value.get() == 20);
    CHECK(rainy::core::container::get<0>(mixed.get()).fulfilled);
    CHECK(winner.get() == 20);

    try {
        errors.get();
        FAIL("expected aggregate error");
    } catch (const aggregate_error &e) {
        CHECK(e.errors.size() == 3);
    }
}

TEST_CASE("coroutine example status chain") {
    auto fetch = [] {
        auto [p, resolve, reject] = promise<int>::make();
        rainy::foundation::concurrency::thread worker([resolve] { resolve(200); });
        worker.join();
        return p;
    };

    bool ok = false, done = false;
    auto log = fetch()
                   .then([](int code) { return code == 200 ? "ok" : "bad"; })
                   .then([&](const char *s) { ok = s[0] == 'o'; })
                   .catch_error([](std::exception_ptr e) { std::rethrow_exception(e); })
                   .finally([&] { done = true; });
    auto both = all(fetch(), fetch());

    flush();

    CHECK(log.is_fulfilled());
    CHECK(ok);
    CHECK(done);
    CHECK(both.get() == rainy::core::container::make_tuple(200, 200));
}
