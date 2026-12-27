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
#include <rainy/foundation/coroutine/awaitable.hpp>
using namespace rainy::foundation::coroutine;
namespace {
    task<int> ready() {
        co_return 2;
    }
    task<> pause_once() {
        co_await yield_to_microtask();
    }
    task<int> child(promise<int> p) {
        co_return co_await await(p);
    }
    task<int> parent(promise<int> p) {
        try {
            int a = co_await ready();
            int b = co_await child(p);
            co_return a + b;
        } catch (int) {
            co_return -1;
        }
    }
    task<int> nested() {
        co_await pause_once();
        co_await pause_once();
        auto t = ready();
        int v = co_await t;
        try {
            co_await t;
        } catch (rainy::core::exceptions::logic::logic_error const &) {
            co_return v;
        }
        co_return 0;
    }
}
TEST_CASE("coroutine nested tasks and exceptions") {
    CHECK(parent(promise<int>::resolve(1)).as_promise().get() == 3);
    CHECK(parent(promise<int>::reject(std::make_exception_ptr(7))).as_promise().get() == -1);
    auto result = nested().as_promise();
    CHECK(result.is_pending());
    flush();
    CHECK(result.get() == 2);
}
TEST_CASE("coroutine concurrent await registration") {
    for (int i = 0; i < 200; i++) {
        auto [p, r, j] = promise<int>::make();
        rainy::foundation::concurrency::thread worker([r] { r(40); });
        auto x = parent(p).as_promise();
        worker.join();
        flush();
        REQUIRE(x.is_fulfilled());
        REQUIRE(x.get() == 42);
    }
}
TEST_CASE("coroutine resume parent on producer thread") {
    auto [p, r, j] = promise<int>::make();
    auto x = parent(p.then([](int v) { return v; }, inline_executor())).as_promise();
    rainy::foundation::concurrency::thread worker([r] { r(7); });
    worker.join();
    REQUIRE(x.is_fulfilled());
    CHECK(x.get() == 9);
}
TEST_CASE("coroutine simultaneous registration and cross-thread resume") {
    for (int i = 0; i < 100; ++i) {
        auto [p, r, j] = promise<int>::make();
        auto source = p.then([](int x) { return x; }, inline_executor());
        rainy::foundation::concurrency::thread worker([r] { r(1); });
        auto result = parent(source).as_promise();
        worker.join();
        REQUIRE(result.is_fulfilled());
        CHECK(result.get() == 3);
    }
}
