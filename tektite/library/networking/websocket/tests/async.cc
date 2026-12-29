/*
 * Copyright 2027 rainy-juzixiao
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
#include <rainy/core/platform.hpp>
#if RAINY_HAS_CXX20
#include <catch2/catch_test_macros.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/websocket/async_client.hpp>
#include <rainy/networking/websocket/implements/async_job.hpp>

namespace {
    using namespace rainy::networking::websocket;

    rain_fn disconnected(async_client &agent) -> rainy::foundation::coroutine::task<bool> {
        auto sent = co_await agent.async_send(message_type::text, "hello");
        auto incoming = co_await agent.async_receive();
        co_return sent.error() == std::errc::not_connected &&incoming.error == std::errc::not_connected;
    }

    TEST_CASE("WebSocket disconnected operations can be awaited", "[ws-async]") {
        async_client agent;
        auto done = disconnected(agent).as_promise();
        for (int i = 0; i < 2000 && done.is_pending(); ++i) {
            rainy::foundation::coroutine::flush();
            rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE_FALSE(done.is_pending());
        CHECK(done.get());
    }


    TEST_CASE("WebSocket worker exceptions settle the operation without replay", "[ws-async]") {
        auto [pending, resolve, reject] = rainy::networking::http::async_result::make();
        unsigned attempts = 0;
        unsigned settlements = 0;
        unsigned recoveries = 0;
        auto observed = pending.then(
            [&](const rainy::networking::http::result &result) {
                ++settlements;
                return result.error();
            },
            rainy::foundation::coroutine::inline_executor());

        implements::async_job task = [&](std::error_code error) {
            if (!error) {
                ++attempts;
                throw std::make_error_code(std::errc::invalid_argument);
            }
            resolve(rainy::networking::http::result(error));
        };

        // A transport exception and even a failing recovery must settle the original promise.
        implements::dispatch_async_job(task, {}, [&](std::error_code failure) {
            ++recoveries;
            CHECK(failure == std::errc::io_error);
            throw failure;
        });

        REQUIRE(pending.is_fulfilled());
        CHECK(pending.get().error() == std::errc::io_error);
        CHECK(observed.get() == std::errc::io_error);
        CHECK(attempts == 1);
        CHECK(recoveries == 1);
        CHECK(settlements == 1);
    }
}
#endif
