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
#ifndef RAINY_NETWORKING_WEBSOCKET_ASYNC_CLIENT_HPP
#define RAINY_NETWORKING_WEBSOCKET_ASYNC_CLIENT_HPP
#include <rainy/core/platform.hpp>
#if RAINY_HAS_CXX20
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/websocket/client.hpp>

namespace rainy::networking::websocket {
    struct async_options {
        client_options connection{};
        std::chrono::milliseconds heartbeat_interval{0};
        std::chrono::milliseconds pong_timeout{5000};
        std::chrono::milliseconds reconnect_delay{1000};
        std::size_t reconnect_attempts{0};
        std::size_t inbox_limit{32};
        std::size_t pending_job_limit{128};
        std::size_t pending_receive_limit{128};
    };

    struct received_message {
        message value;
        std::error_code error;
        explicit operator bool() const noexcept {
            return !error;
        }
    };
    using receive_result = foundation::coroutine::promise<received_message>;

    inline rain_fn operator co_await(receive_result pending)->decltype(auto) {
        return foundation::coroutine::await(utility::move(pending));
    }

    // One worker owns the transport. Queued operations own their arguments.
    class RAINY_TOOLKIT_API async_client {
    public:
        explicit async_client(async_options options = {});
        ~async_client();
        async_client(const async_client &) = delete;
        async_client &operator=(const async_client &) = delete;

        rain_fn async_connect(core::text::string_view url) -> http::async_result;
        rain_fn async_send(message_type type, core::text::string_view payload) -> http::async_result;
        rain_fn async_receive() -> receive_result;
        rain_fn async_close(close_code code = close_code::normal, core::text::string_view reason = {}) -> http::async_result;
        RAINY_NODISCARD rain_fn is_open() const noexcept -> bool;

    private:
        struct state;
        core::memory::shared_ptr<state> state_;
        foundation::concurrency::thread worker_;
    };
}
#endif
#endif
