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
#include <rainy/foundation/coroutine/coroutine.hpp>
#include <rainy/foundation/io/io_context.hpp>

using namespace rainy::foundation::coroutine;
namespace cc = rainy::foundation::concurrency;

TEST_CASE("coroutine monad bridge") {
    cc::promise<int> a, b, c;
    auto f = a.get_monad_future();
    auto p = from_monad_future(rainy::utility::move(f));
    CHECK_FALSE(f.valid());

    a.set_value(4);
    CHECK(p.get() == 4);

    auto q = from_monad_future(b.get_monad_future());
    b.set_exception(std::make_exception_ptr(1));
    CHECK_THROWS_AS(q.get(), int);

    auto shared = c.get_monad_future().share();
    c.set_value(9);
    CHECK(from_monad_future(shared).get() == 9);

    auto x = []() {
        cc::promise<int> z;
        auto f = z.get_monad_future();
        z.set_value(3);
        return from_monad_future(rainy::utility::move(f));
    }();
    CHECK(x.get() == 3);
}

TEST_CASE("coroutine io bridge") {
    rainy::foundation::io::io_context ctx;
    io_executor ex(ctx);
    auto p = promise<int>::resolve(1).then([](int v) { return v + 1; }, ex).then([](int x) { return x + 1; });
    CHECK(p.is_pending());

    ctx.run();

    REQUIRE(p.is_fulfilled());
    CHECK(p.get() == 3);
}
