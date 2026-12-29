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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_ASYNC_JOB_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_ASYNC_JOB_HPP
#include <rainy/core/functional/delegate.hpp>
#include <system_error>

namespace rainy::networking::websocket::implements {
    using async_job = functional::move_only_delegate<void(std::error_code)>;

    // The error branch settles a queued operation and repairs its admission counters.
    // Never repeat the transport operation after it throws.
    template <typename Fx>
    rain_fn dispatch_async_job(async_job &task, std::error_code error, Fx &&recover) -> void {
        try {
            task(error);
        } catch (...) {
            if (!error) {
                error = std::make_error_code(std::errc::io_error);
                try {
                    recover(error);
                } catch (...) {
                    // A transport cleanup failure cannot suppress the operation's settlement.
                }
            }
            try {
                task(error);
            } catch (...) {
                // Promise ownership still guarantees rejection if the resolver itself fails.
            }
        }
    }
}
#endif
