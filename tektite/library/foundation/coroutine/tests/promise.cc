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
#include <rainy/foundation/coroutine/promise.hpp>

using namespace rainy::foundation::coroutine;

TEST_CASE("coroutine type deduction") {
    auto p = promise<int>::resolve(1);
    static_assert(rainy::type_traits::type_relations::is_same_v<decltype(p.then([](int) {})), promise<void>>);
    static_assert(
        rainy::type_traits::type_relations::is_same_v<decltype(p.then([](int) { return promise<long>::resolve(1); })), promise<long>>);
    SUCCEED();
}

TEST_CASE("coroutine asynchronous chain") {
    auto p = promise<int>::resolve(2)
                 .then([n = rainy::core::memory::make_nebula<int>(3)](int x) { return promise<int>::resolve(x + *n); })
                 .then([](int x) { return x * 2; })
                 .then([](int x) { return x == 10; });
    REQUIRE(p.is_pending());

    flush();

    REQUIRE(p.get());
}

TEST_CASE("coroutine branch selection and flattening") {
    auto bad = promise<int>::reject(std::make_exception_ptr(1));
    auto success = promise<int>::resolve(5);
    auto a = bad.then(nullptr, [](auto) { return 3; });
    auto b = success.then(nullptr);
    auto c = bad.then([](int) { return 0; }, [](auto) { return promise<int>::resolve(4); });
    auto d = success.then([](int) { return promise<void>::resolve(); }, nullptr);
    auto e = success.finally([bad] { return bad; });
    auto f = success.then([](int) -> int { throw 1; }).finally([] {}).catch_error([](auto) { return promise<int>::resolve(-1); });

    flush();

    CHECK(a.get() == 3);
    CHECK(b.get() == 5);
    CHECK(c.get() == 4);
    CHECK(d.is_fulfilled());
    CHECK(e.is_rejected());
    CHECK(f.get() == -1);
}

TEST_CASE("coroutine long chain does not grow the stack") {
    auto p = promise<int>::resolve(0);

    for (int i = 0; i < 2048; ++i) {
        p = p.then([](int n) { return n + 1; });
    }

    flush();

    REQUIRE(p.is_fulfilled());
    CHECK(p.get() == 2048);
}
