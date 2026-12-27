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
#include <rainy/core/text/print.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/coroutine/coroutine.hpp>
using namespace rainy::foundation::coroutine;

promise<int> fetch_status() {
    auto [p, resolve, reject] = promise<int>::make();
    rainy::foundation::concurrency::thread([resolve = rainy::utility::move(resolve)] { resolve(200); }).detach();
    return p;
}
task<int> compute() {
    int a = co_await await(fetch_status());
    int b = co_await await(fetch_status());
    co_return a + b;
}
task<int> outer() {
    int v = co_await compute();
    co_return v + 1;
}
int main() {
    auto log = fetch_status()
                   .then([](int code) { return code == 200 ? "ok" : "bad"; })
                   .then([](const char *s) { rainy::core::text::println("{}", s); })
                   .catch_error([](std::exception_ptr e) {
                       try {
                           std::rethrow_exception(e);
                       } catch (const rainy::core::exceptions::exception &ex) {
                           rainy::core::text::println("err: {}", ex.what());
                       } catch (...) {
                           rainy::core::text::println("request failed");
                           throw;
                       }
                   })
                   .finally([] { rainy::core::text::println("done"); });
    auto both = all(fetch_status(), fetch_status());
    auto result = outer().as_promise();
    while (log.is_pending() || both.is_pending() || result.is_pending()) {
        flush();
        rainy::foundation::concurrency::this_thread::yield();
    }
    log.get();
    auto [a, b] = both.get();
    rainy::core::text::println("{} + {} + 1 = {}", a, b, result.get());
    return result.get() == 401 ? 0 : 1;
}
