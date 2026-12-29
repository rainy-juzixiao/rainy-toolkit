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
#ifndef RAINY_FOUNDATION_IO_NETWORK_IMPLEMENTS_WAIT_HOOK_HPP
#define RAINY_FOUNDATION_IO_NETWORK_IMPLEMENTS_WAIT_HOOK_HPP
#include <rainy/core/functional/delegate.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>

namespace rainy::foundation::io::net::implements {
    // An optional thread-bound dispatcher can suspend the current operation instead
    // of blocking the entire thread. No hook is installed on synchronous callers.
    using wait_hook = void (*)(native_socket_t, short, deadline, const core::concurrency::atomic<bool> *,
                               const core::concurrency::atomic<bool> *) noexcept;
#if RAINY_USING_WINDOWS
    // Any waiter may dequeue from the process-wide completion port. The owner
    // event lets the reactor that issued the request resume without polling.
    using native_wake = void *;
    RAINY_TOOLKIT_API rain_fn exchange_native_wake(native_wake next) noexcept -> native_wake;
#endif
    // The resolver may finish after the caller cancels. Its job must own its inputs and output.
    RAINY_TOOLKIT_API rain_fn run_resolver_job(functional::move_only_delegate<void()> job, deadline limit,
                                               const core::concurrency::atomic<bool> *cancel) -> std::error_code;

    RAINY_TOOLKIT_API rain_fn native_completion_error() noexcept -> std::error_code;
    RAINY_TOOLKIT_API rain_fn drain_native(int timeout_ms) noexcept -> void;
#if RAINY_USING_WINDOWS
    RAINY_TOOLKIT_API rain_fn drain_native(native_wake owner, int timeout_ms) noexcept -> void;
#endif
    RAINY_TOOLKIT_API rain_fn exchange_wait_hook(wait_hook next) noexcept -> wait_hook;
}
#endif
