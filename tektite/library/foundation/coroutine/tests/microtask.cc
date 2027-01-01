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
#include <rainy/core/text/string.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/coroutine/promise.hpp>

using namespace rainy::foundation::coroutine;
using P = promise<int>;

TEST_CASE("coroutine rejection recovery and cleanup") {
    auto bad = P::reject(std::make_exception_ptr(1));
    int n = 0;
    auto a = bad.then([&](int) { ++n; }).finally([&] { ++n; });
    auto b = bad.catch_error([](auto) { return 7; }).catch_error([](auto) { return 0; });
    auto c = bad.catch_error([](auto) -> int { throw 2; });
    auto d = P::resolve(1).then([](int) { throw 3; });
    auto e = bad.finally([] { throw rainy::core::exceptions::logic::logic_error("override"); });
    auto [gate, done, fail] = promise<void>::make();
    auto g = P::resolve(8).finally([gate] { return gate; });

    flush();

    CHECK(n == 1);
    CHECK_THROWS_AS(a.get(), int);
    CHECK(b.get() == 7);
    CHECK_THROWS_AS(c.get(), int);
    CHECK_THROWS_AS(d.get(), int);
    CHECK_THROWS_AS(e.get(), rainy::core::exceptions::logic::logic_error);
    CHECK(g.is_pending());

    done();
    flush();

    CHECK(g.get() == 8);
}

TEST_CASE("coroutine post failure") {
    struct broken : executor {
        rain_fn post(move_only_delegate<void()>) -> void override {
            throw 4;
        }
    } ex;
    auto p = P::resolve(1).then([](int) {}, ex);

    REQUIRE(p.is_rejected());
    CHECK_THROWS_AS(p.get(), int);
}

TEST_CASE("coroutine post failure reaches catch_error exactly once") {
    struct throwing_executor : executor {
        rainy::core::exceptions::runtime::runtime_error failure{"post exploded"};

        rain_fn post(move_only_delegate<void()>) -> void override {
            throw failure;
        }
    } ex;
    int calls = 0;
    rainy::core::text::string reason;
    auto recovered = P::resolve(1).then([](int n) { return n; }, ex).catch_error([&](std::exception_ptr e) {
        ++calls;

        try {
            std::rethrow_exception(e);
        } catch (const rainy::core::exceptions::runtime::runtime_error &error) {
            reason = error.what();
        }

        return 42;
    });

    flush();

    CHECK(calls == 1);
    CHECK(reason == ex.failure.what());
    REQUIRE(recovered.is_fulfilled());
    CHECK(recovered.get() == 42);
}

TEST_CASE("coroutine producer abandoned") {
    auto p = []() {
        auto [x, r, j] = P::make();
        return x.then([](int n) { return n; });
    }();
    auto q = p.catch_error([](auto e) {
        try {
            std::rethrow_exception(e);
        } catch (rainy::core::exceptions::runtime::system_error const &x) {
            return x.code().value();
        }
    });

    flush();

    CHECK(q.get() == 3);
}

TEST_CASE("coroutine concurrent settlement and registration order") {
    auto [p, r, j] = P::make();
    int n = 0;
    p.then([&](int) { n = 1; });
    p.then([&](int) { n *= 2; });

    {
        rainy::foundation::concurrency::thread t[8];

        for (int i = 0; i < 8; ++i) {
            t[i] = rainy::foundation::concurrency::thread([r, i] { r(i); });
        }

        for (auto &worker: t) {
            worker.join();
        }
    }

    j(std::make_exception_ptr(3));
    REQUIRE(p.is_fulfilled());
    CHECK(microtask_executor::has_pending());

    flush();

    CHECK(n == 2);
}

TEST_CASE("coroutine microtasks keep FIFO order across reentrant posts") {
    microtask_executor ex;
    int order = 0;
    ex.post([&] {
        order = 1;
        ex.post([&] { order = order * 10 + 3; });
    });
    ex.post([&] { order = order * 10 + 2; });

    CHECK(flush() == 3);
    CHECK(order == 123);
    CHECK_FALSE(microtask_executor::has_pending());
}

TEST_CASE("coroutine throwing observer cannot block sibling or late subscribers") {
    struct broken : executor {
        rain_fn post(move_only_delegate<void()>) -> void override {
            throw 1;
        }
    };

    auto [source, resolve, reject] = P::make();
    int calls = 0;
    source.observe(
        [&](auto result) {
            ++calls;
            CHECK(result.error != nullptr);
            throw 2;
        },
        rainy::core::memory::make_shared<broken>());
    auto sibling = source.then([](int n) { return n + 1; });

    resolve(41);
    flush();

    auto late = source.then([](int n) { return n + 2; });
    flush();

    CHECK(calls == 1);
    CHECK(source.is_fulfilled());
    CHECK(sibling.is_fulfilled());
    CHECK(late.is_fulfilled());

    if (sibling.is_fulfilled() && late.is_fulfilled()) {
        CHECK(sibling.get() == 42);
        CHECK(late.get() == 43);
    }
}
