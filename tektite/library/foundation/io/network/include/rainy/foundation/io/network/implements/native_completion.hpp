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
#ifndef RAINY_FOUNDATION_IO_NETWORK_IMPLEMENTS_NATIVE_COMPLETION_HPP
#define RAINY_FOUNDATION_IO_NETWORK_IMPLEMENTS_NATIVE_COMPLETION_HPP
#include <rainy/foundation/io/network/implements/wait_hook.hpp>
#if defined(__linux__)
#include <liburing.h>
#elif RAINY_USING_WINDOWS
#include <mswsock.h>
#endif

namespace rainy::foundation::io::net::implements {
    namespace {
        enum class native_action {
            read,
            write,
            ready,
            connect,
            accept
        };
#if RAINY_USING_WINDOWS
        struct accept_buffer {
            SOCKET socket = INVALID_SOCKET;
            static constexpr DWORD address_size = sizeof(sockaddr_storage) + 16;
            char addresses[2 * address_size]{};
        };
#endif
        // This object lives on the suspended session stack. Neither the stack nor
        // the application buffer can be released before the original completion.
        struct native_request {
#if RAINY_USING_WINDOWS
            struct completion_packet : OVERLAPPED {
                native_request *owner;
            } packet{};
            // Set only while the request runs inside a reactor session.
            native_wake owner_wake = nullptr;
            SRWLOCK handoff = SRWLOCK_INIT;
#endif
            core::concurrency::atomic<bool> done{false};
            int result = 0;

#if RAINY_USING_WINDOWS
            rain_fn publish(int transferred, native_wake waiting) noexcept -> void {
                // The owner may observe done even before SetEvent returns. Keep the
                // suspended request and its reactor event alive through notification.
                const auto wake = owner_wake;
                AcquireSRWLockExclusive(&handoff);
                result = transferred;
                done.store(true);
                if (wake && wake != waiting) {
                    static_cast<void>(SetEvent(static_cast<HANDLE>(wake)));
                }
                ReleaseSRWLockExclusive(&handoff);
            }

            rain_fn consume() noexcept -> int {
                // Only called after done, never while waiting for kernel I/O.
                AcquireSRWLockExclusive(&handoff);
                const int transferred = result;
                ReleaseSRWLockExclusive(&handoff);
                return transferred;
            }
#endif
        };

#if defined(__linux__)
        struct completion_ring {
            io_uring ring{};
            const int status = io_uring_queue_init(512, &ring, 0);
            const bool initialized = status == 0;

            ~completion_ring() {
                if (initialized) {
                    io_uring_queue_exit(&ring);
                }
            }

            rain_fn next() noexcept -> io_uring_sqe * {
                return initialized ? io_uring_get_sqe(&ring) : nullptr;
            }

            rain_fn submit(io_uring_sqe *sqe) noexcept -> bool {
                // This ring has one submitter and no SQPOLL. If the kernel did
                // not consume the last entry, remove every reference to the
                // caller's stack before allowing the synchronous fallback.
                int rc;
                do {
                    rc = io_uring_submit(&ring);
                } while (rc == -EINTR && io_uring_sq_ready(&ring));
                if (!io_uring_sq_ready(&ring)) {
                    return true;
                }
                io_uring_prep_nop(sqe);
                io_uring_sqe_set_data(sqe, nullptr);
                return false;
            }
        };
        thread_local completion_ring completions;
#elif RAINY_USING_WINDOWS
        // A keep-alive socket can change worker threads. Keep its completion
        // port stable and publish the result back to its current owner.
        struct completion_port {
            // Reactors already own their threads. A CPU-sized port limit can leave every
            // runnable reactor polling a signaled port without being allowed to dequeue,
            // even when draining cancelled operations during shutdown.
            HANDLE handle = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, MAXDWORD);

            const DWORD error = handle ? ERROR_SUCCESS : GetLastError();

            ~completion_port() {
                if (handle) {
                    CloseHandle(handle);
                }
            }
        } completions;
#endif

        rain_fn begin_native(native_request &op, native_socket_t fd, native_action action, void *data, int size,
                             bool &associated) noexcept -> bool {
#if defined(__linux__)
            auto *sqe = completions.next();
            if (!sqe) {
                return false;
            }
            switch (action) {
                case native_action::accept:
                    io_uring_prep_accept(sqe, fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                    break;
                case native_action::ready:
                    io_uring_prep_poll_add(sqe, fd, size);
                    break;
                case native_action::read:
                    io_uring_prep_recv(sqe, fd, data, size, 0);
                    break;
                case native_action::write:
                    io_uring_prep_send(sqe, fd, data, size, MSG_NOSIGNAL);
                    break;
                case native_action::connect:
                    io_uring_prep_connect(sqe, fd, static_cast<sockaddr *>(data), size);
                    break;
            }
            io_uring_sqe_set_data(sqe, &op);
            return completions.submit(sqe);
#elif RAINY_USING_WINDOWS
            if (action == native_action::ready && size != POLLIN) {
                return false;
            }
            if (!associated) {
                if (!completions.handle || !CreateIoCompletionPort(reinterpret_cast<HANDLE>(fd), completions.handle, 0, 0)) {
                    return false;
                }
                associated = true;
            }
            op.packet.owner = &op;
            if (action == native_action::accept) {
                auto &target = *static_cast<accept_buffer *>(data);
                GUID id = WSAID_ACCEPTEX;
                LPFN_ACCEPTEX accept_ex = nullptr;
                DWORD bytes = 0;
                sockaddr_storage local{};
                int length = sizeof(local);
                if (getsockname(fd, reinterpret_cast<sockaddr *>(&local), &length) != 0 ||
                    WSAIoctl(fd, SIO_GET_EXTENSION_FUNCTION_POINTER, &id, sizeof(id), &accept_ex, sizeof(accept_ex), &bytes, nullptr,
                             nullptr) != 0) {
                    return false;
                }
                target.socket = WSASocketW(local.ss_family, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
                if (target.socket == INVALID_SOCKET) {
                    return false;
                }
                if (accept_ex(fd, target.socket, target.addresses, 0, target.address_size, target.address_size, &bytes, &op.packet)) {
                    return true;
                }
            } else if (action == native_action::connect) {
                GUID id = WSAID_CONNECTEX;
                LPFN_CONNECTEX connect_ex = nullptr;
                DWORD bytes = 0;
                if (WSAIoctl(fd, SIO_GET_EXTENSION_FUNCTION_POINTER, &id, sizeof(id), &connect_ex, sizeof(connect_ex), &bytes, nullptr,
                             nullptr) != 0) {
                    return false;
                }
                sockaddr_storage local{};
                local.ss_family = static_cast<sockaddr *>(data)->sa_family;
                if (::bind(fd, reinterpret_cast<sockaddr *>(&local), size) != 0) {
                    return false;
                }
                if (connect_ex(fd, static_cast<sockaddr *>(data), size, nullptr, 0, nullptr, &op.packet)) {
                    return true;
                }
            } else {
                WSABUF buffer{action == native_action::ready ? 0UL : static_cast<ULONG>(size), static_cast<char *>(data)};
                DWORD flags = 0;
                const int rc = action == native_action::write ? WSASend(fd, &buffer, 1, nullptr, 0, &op.packet, nullptr)
                                                              : WSARecv(fd, &buffer, 1, nullptr, &flags, &op.packet, nullptr);
                if (rc == 0) {
                    return true;
                }
            }
            const int error = WSAGetLastError();
            if (error == WSA_IO_PENDING) {
                return true;
            }
            op.publish(-error, op.owner_wake);
            return true;
#else
            return false;
#endif
        }

        rain_fn cancel_native(native_request &op, native_socket_t fd) noexcept -> bool {
#if defined(__linux__)
            auto *sqe = completions.next();
            if (!sqe) {
                return false;
            }
            io_uring_prep_cancel(sqe, &op, 0);
            io_uring_sqe_set_data(sqe, nullptr);
            return completions.submit(sqe);
#elif RAINY_USING_WINDOWS
            return CancelIoEx(reinterpret_cast<HANDLE>(fd), &op.packet) || GetLastError() == ERROR_NOT_FOUND;
#else
            return false;
#endif
        }

#if RAINY_USING_WINDOWS
        rain_fn harvest_native(native_wake waiting, int timeout_ms) noexcept -> bool {
            bool harvested = false;
            for (unsigned i = 0; i < 256; ++i) {
                DWORD bytes = 0;
                ULONG_PTR key = 0;
                OVERLAPPED *packet = nullptr;
                const BOOL ok = GetQueuedCompletionStatus(completions.handle, &bytes, &key, &packet, i ? 0 : timeout_ms);
                if (!packet) {
                    break;
                }
                harvested = true;
                auto *op = static_cast<native_request::completion_packet *>(packet)->owner;
                const int transferred = ok ? static_cast<int>(bytes) : -static_cast<int>(GetLastError());
                op->publish(transferred, waiting);
            }
            return harvested;
        }
#endif
    }

    rain_fn native_completion_error() noexcept -> std::error_code {
#if defined(__linux__)
        return {-completions.status, std::generic_category()};
#elif RAINY_USING_WINDOWS
        return {static_cast<int>(completions.error), std::system_category()};
#else
        return std::make_error_code(std::errc::operation_not_supported);
#endif
    }

    rain_fn drain_native(int timeout_ms) noexcept -> void {
#if defined(__linux__)
        auto &ring = completions.ring;
        if (!completions.initialized) {
            return;
        }
        io_uring_cqe *cqe = nullptr;
        __kernel_timespec ts{timeout_ms / 1000, (timeout_ms % 1000) * 1000000LL};
        int rc = timeout_ms ? io_uring_wait_cqe_timeout(&ring, &cqe, &ts) : io_uring_peek_cqe(&ring, &cqe);
        while (rc == 0) {
            if (auto *op = static_cast<native_request *>(io_uring_cqe_get_data(cqe))) {
                op->result = cqe->res;
                op->done.store(true);
            }
            io_uring_cqe_seen(&ring, cqe);
            rc = io_uring_peek_cqe(&ring, &cqe);
        }
#elif RAINY_USING_WINDOWS
        harvest_native(nullptr, timeout_ms);
#endif
    }

#if RAINY_USING_WINDOWS
    rain_fn drain_native(native_wake owner, int timeout_ms) noexcept -> void {
        if (!owner) {
            drain_native(timeout_ms);
            return;
        }
        if (!completions.handle) {
            return;
        }
        if (harvest_native(owner, 0)) {
            return;
        }
        if (timeout_ms <= 0) {
            return;
        }
        HANDLE handles[2] = {completions.handle, static_cast<HANDLE>(owner)};
        const DWORD status = WaitForMultipleObjects(2, handles, FALSE, static_cast<DWORD>(timeout_ms));
        if (status == WAIT_OBJECT_0 || status == WAIT_OBJECT_0 + 1) {
            harvest_native(owner, 0);
        }
    }
#endif
}
#endif
