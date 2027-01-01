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
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <rainy/foundation/io/executor/implements/io_context.hpp>
#include <rainy/foundation/io/network/implements/sock.hpp>

// clang-format off
#include <winsock2.h>
#include <mswsock.h>
#include <ws2tcpip.h>
#include <iostream>
// clang-format on

namespace rainy::foundation::io::net::implements {
    struct wsa_init {
        wsa_init() {
            WSADATA wd{};
            std::ignore = ::WSAStartup(MAKEWORD(2, 2), &wd);
        }

        ~wsa_init() {
            ::WSACleanup();
        }
    };

    static wsa_init g_wsa;

    using io::implements::completion_op;
    using io::implements::io_context_impl_base;
    using io::implements::op_result;

    struct iocp_op : completion_op {
        OVERLAPPED overlapped{};
        HANDLE associated_handle{INVALID_HANDLE_VALUE};
        DWORD transferred{0};
        completion_op *linked_op{nullptr};

        explicit iocp_op(fn_type f) noexcept : completion_op(f) {
        }

        static iocp_op *from_overlapped(OVERLAPPED *ov) noexcept {
            return reinterpret_cast<iocp_op *>(reinterpret_cast<char *>(ov) - offsetof(iocp_op, overlapped));
        }
    };

    struct socket_iocp_op : iocp_op {
        SOCKET sock{INVALID_SOCKET};
        enum class op_type : uint8_t {
            none,
            connect,
            accept
        } type{op_type::none};
        completion_op *outer{nullptr};
        io_context::executor_type executor;

        explicit socket_iocp_op(completion_op *op, io_context::executor_type executor) noexcept : iocp_op(&do_complete), executor{executor} {
            outer = op;
        }

        static void do_complete(completion_op *self, const op_result &result, bool cancelled) {
            auto *iop = static_cast<socket_iocp_op *>(self);
            op_result forwarded = result;
            if (iop->type == op_type::accept) {
                const SOCKET client = reinterpret_cast<SOCKET>(iop->associated_handle);
                if (!cancelled && result.error_code == 0) {
                    ::setsockopt(client, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT, reinterpret_cast<char *>(&iop->sock), sizeof(SOCKET));
                    forwarded.bytes_transferred = static_cast<std::size_t>(client);
                } else {
                    ::closesocket(client);
                    forwarded.bytes_transferred = 0;
                }
            } else if (!cancelled && result.error_code == 0 && iop->type == op_type::connect) {
                ::setsockopt(iop->sock, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, nullptr, 0);
            }
            completion_op *outer = iop->outer;
            delete iop;
            outer->complete(forwarded, cancelled);
        }
    };

    struct win32_socket_proxy : io_context::executor_type {
        using executor_type::associate_handle;
        using executor_type::post_immediate_completion;
    };


    std::error_code last_wsa_error() noexcept {
        return std::error_code{::WSAGetLastError(), std::system_category()};
    }

    class win_socket_impl final : public socket_impl_base {
    public:
        win_socket_impl() = default;

        ~win_socket_impl() override {
            if (is_open()) {
                std::error_code ec;
                close();
            }
        }

        std::error_code open(int af, int type, int proto) noexcept override {
            if (is_open()) {
                return std::error_code{WSAEISCONN, std::system_category()};
            }
            sock_ = ::WSASocketW(af, type, proto, nullptr, 0, WSA_FLAG_OVERLAPPED);
            if (sock_ == INVALID_SOCKET) {
                return last_wsa_error();
            }
            af_ = af;
            type_ = type;
            proto_ = proto;
            return {};
        }

        std::error_code assign(int af, int type, int proto, native_socket_t native_sock) noexcept override {
            if (is_open()) {
                close();
            }
            sock_ = static_cast<SOCKET>(native_sock);
            af_ = af;
            type_ = type;
            proto_ = proto;
            return {};
        }

        native_socket_t release() noexcept override {
            native_socket_t s = static_cast<native_socket_t>(sock_);
            sock_ = INVALID_SOCKET;
            return s;
        }

        std::error_code close() noexcept override {
            if (sock_ == INVALID_SOCKET) {
                return {};
            }
            int ret = ::closesocket(sock_);
            sock_ = INVALID_SOCKET;
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code cancel() noexcept override {
            if (sock_ == INVALID_SOCKET) {
                return {};
            }
            if (!::CancelIoEx(reinterpret_cast<HANDLE>(sock_), nullptr)) {
                DWORD err = ::GetLastError();
                if (err != ERROR_NOT_FOUND) {
                    return std::error_code{static_cast<int>(err), std::system_category()};
                }
            }
            return {};
        }

        bool is_open() const noexcept override {
            return sock_ != INVALID_SOCKET;
        }

        native_socket_t native_handle() const noexcept override {
            return static_cast<native_socket_t>(sock_);
        }

        std::error_code set_option(const socket_option &opt) noexcept override {
            int ret = ::setsockopt(sock_, opt.level, opt.name, static_cast<const char *>(opt.value), static_cast<int>(opt.value_size));
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code get_option(socket_option &opt) const noexcept override {
            int len = static_cast<int>(opt.value_size);
            int ret = ::getsockopt(sock_, opt.level, opt.name, static_cast<char *>(const_cast<void *>(opt.value)), &len);
            opt.value_size = static_cast<std::size_t>(len);
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code set_non_blocking(bool mode) noexcept override {
            non_blocking_ = mode;
            u_long arg = mode ? 1u : 0u;
            int ret = ::ioctlsocket(sock_, FIONBIO, &arg);
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        bool non_blocking() const noexcept override {
            return non_blocking_;
        }

        std::error_code set_native_non_blocking(bool mode) noexcept override {
            native_non_blocking_ = mode;
            u_long arg = mode ? 1u : 0u;
            int ret = ::ioctlsocket(sock_, FIONBIO, &arg);
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        bool native_non_blocking() const noexcept override {
            return native_non_blocking_;
        }

        std::error_code bind(const raw_endpoint &ep) noexcept override {
            int ret = ::bind(sock_, reinterpret_cast<const ::sockaddr *>(ep.data), static_cast<int>(ep.size));
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code connect(const raw_endpoint &ep) noexcept override {
            int ret = ::connect(sock_, reinterpret_cast<const ::sockaddr *>(ep.data), static_cast<int>(ep.size));
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code listen(int backlog) noexcept override {
            int ret = ::listen(sock_, backlog);
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code shutdown(shutdown_how how) noexcept override {
            int sd = (how == shutdown_how::receive) ? SD_RECEIVE : (how == shutdown_how::send) ? SD_SEND : SD_BOTH;
            int ret = ::shutdown(sock_, sd);
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code local_endpoint(raw_endpoint &ep) const noexcept override {
            int len = static_cast<int>(sizeof(ep.data));
            int ret = ::getsockname(sock_, reinterpret_cast<::sockaddr *>(ep.data), &len);
            if (ret == 0) {
                ep.size = static_cast<std::size_t>(len);
                ep.family = reinterpret_cast<::sockaddr *>(ep.data)->sa_family;
            }
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::error_code remote_endpoint(raw_endpoint &ep) const noexcept override {
            int len = static_cast<int>(sizeof(ep.data));
            int ret = ::getpeername(sock_, reinterpret_cast<::sockaddr *>(ep.data), &len);
            if (ret == 0) {
                ep.size = static_cast<std::size_t>(len);
                ep.family = reinterpret_cast<::sockaddr *>(ep.data)->sa_family;
            }
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        std::ptrdiff_t send(const void *buf, std::size_t len, message_flags_t flags, std::error_code &ec) noexcept override {
            WSABUF wb{static_cast<ULONG>(len), const_cast<char *>(static_cast<const char *>(buf))};
            DWORD sent = 0;
            int ret = ::WSASend(sock_, &wb, 1, &sent, static_cast<DWORD>(flags), nullptr, nullptr);
            if (ret == SOCKET_ERROR) {
                ec = last_wsa_error();
                return -1;
            }
            ec.clear();
            return static_cast<std::ptrdiff_t>(sent);
        }

        std::ptrdiff_t receive(void *buf, std::size_t len, message_flags_t flags, std::error_code &ec) noexcept override {
            WSABUF wb{static_cast<ULONG>(len), static_cast<char *>(buf)};
            DWORD recvd = 0;
            DWORD f = static_cast<DWORD>(flags);
            int ret = ::WSARecv(sock_, &wb, 1, &recvd, &f, nullptr, nullptr);
            if (ret == SOCKET_ERROR) {
                ec = last_wsa_error();
                return -1;
            }
            ec.clear();
            return static_cast<std::ptrdiff_t>(recvd);
        }

        std::ptrdiff_t send_to(const void *buf, std::size_t len, message_flags_t flags, const raw_endpoint &dest,
                               std::error_code &ec) noexcept override {
            WSABUF wb{static_cast<ULONG>(len), const_cast<char *>(static_cast<const char *>(buf))};
            DWORD sent = 0;
            int ret = ::WSASendTo(sock_, &wb, 1, &sent, static_cast<DWORD>(flags), reinterpret_cast<const ::sockaddr *>(dest.data),
                                  static_cast<int>(dest.size), nullptr, nullptr);
            if (ret == SOCKET_ERROR) {
                ec = last_wsa_error();
                return -1;
            }
            ec.clear();
            return static_cast<std::ptrdiff_t>(sent);
        }

        std::ptrdiff_t receive_from(void *buf, std::size_t len, message_flags_t flags, raw_endpoint &sender,
                                    std::error_code &ec) noexcept override {
            WSABUF wb{static_cast<ULONG>(len), static_cast<char *>(buf)};
            DWORD recvd = 0;
            DWORD f = static_cast<DWORD>(flags);
            int from_len = static_cast<int>(sizeof(sender.data));
            int ret =
                ::WSARecvFrom(sock_, &wb, 1, &recvd, &f, reinterpret_cast<::sockaddr *>(sender.data), &from_len, nullptr, nullptr);
            if (ret == SOCKET_ERROR) {
                ec = last_wsa_error();
                return -1;
            }
            sender.size = static_cast<std::size_t>(from_len);
            sender.family = reinterpret_cast<::sockaddr *>(sender.data)->sa_family;
            ec.clear();
            return static_cast<std::ptrdiff_t>(recvd);
        }

        native_socket_t accept(raw_endpoint *peer_ep, std::error_code &ec) noexcept override {
            SOCKET client;
            if (peer_ep) {
                int len = static_cast<int>(sizeof(peer_ep->data));
                client = ::accept(sock_, reinterpret_cast<::sockaddr *>(peer_ep->data), &len);
                if (client != INVALID_SOCKET) {
                    peer_ep->size = static_cast<std::size_t>(len);
                    peer_ep->family = reinterpret_cast<::sockaddr *>(peer_ep->data)->sa_family;
                }
            } else {
                client = ::accept(sock_, nullptr, nullptr);
            }
            if (client == INVALID_SOCKET) {
                ec = last_wsa_error();
                return invalid_socket_value;
            }
            ec.clear();
            return static_cast<native_socket_t>(client);
        }

        std::size_t available(std::error_code &ec) const noexcept override {
            u_long avail = 0;
            int ret = ::ioctlsocket(sock_, FIONREAD, &avail);
            if (ret == SOCKET_ERROR) {
                ec = last_wsa_error();
                return 0;
            }
            ec.clear();
            return static_cast<std::size_t>(avail);
        }

        bool at_mark(std::error_code &ec) const noexcept override {
            u_long oob = 0;
            int ret = ::ioctlsocket(sock_, SIOCATMARK, &oob);
            if (ret == SOCKET_ERROR) {
                ec = last_wsa_error();
                return false;
            }
            ec.clear();
            return oob != 0;
        }

        std::error_code io_control(unsigned long cmd, void *arg) noexcept override {
            int ret = ::ioctlsocket(sock_, static_cast<long>(cmd), static_cast<u_long *>(arg));
            return ret == 0 ? std::error_code{} : last_wsa_error();
        }

        void async_connect(const raw_endpoint &ep, io_context::executor_type executor, completion_op *op) noexcept override {
            if (sock_ == INVALID_SOCKET) {
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
                return;
            }

            ::sockaddr_storage any{};
            any.ss_family = static_cast<ADDRESS_FAMILY>(af_);
            int any_len = (af_ == AF_INET6) ? static_cast<int>(sizeof(::sockaddr_in6)) : static_cast<int>(sizeof(::sockaddr_in));

            if (::bind(sock_, reinterpret_cast<::sockaddr *>(&any), any_len) == SOCKET_ERROR) {
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
                return;
            }
            bind_to_iocp(executor);
            auto *iop = new socket_iocp_op(op, executor);
            ::ZeroMemory(&iop->overlapped, sizeof(OVERLAPPED));
            iop->type = socket_iocp_op::op_type::connect;
            iop->sock = sock_;
            LPFN_CONNECTEX connect_ex = get_connect_ex();
            if (!connect_ex) {
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
                return;
            }

            DWORD bytes = 0;
            BOOL ok = connect_ex(sock_, reinterpret_cast<const ::sockaddr *>(ep.data), static_cast<int>(ep.size), nullptr, 0, &bytes,
                                 &iop->overlapped);
            if (!ok && ::WSAGetLastError() != ERROR_IO_PENDING) {
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
            }
        }

        void async_send(const void *buf, std::size_t len, message_flags_t flags, io_context::executor_type executor,
                        completion_op *op) noexcept override {
            bind_to_iocp(executor);
            auto *iop = new socket_iocp_op(op, executor);
            WSABUF wb{static_cast<ULONG>(len), const_cast<char *>(static_cast<const char *>(buf))};
            DWORD sent = 0;

            int ret = ::WSASend(sock_, &wb, 1, &sent, static_cast<DWORD>(flags), &iop->overlapped, nullptr);
            if (ret == SOCKET_ERROR && ::WSAGetLastError() != WSA_IO_PENDING) {
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
            }
        }

        void async_receive(void *buf, std::size_t len, message_flags_t flags, io_context::executor_type executor,
                           completion_op *op) noexcept override {
            bind_to_iocp(executor);
            auto *iop = new socket_iocp_op(op, executor);
            WSABUF wb{static_cast<ULONG>(len), static_cast<char *>(buf)};
            DWORD recvd = 0;
            DWORD f = static_cast<DWORD>(flags);

            int ret = ::WSARecv(sock_, &wb, 1, &recvd, &f, &iop->overlapped, nullptr);
            if (ret == SOCKET_ERROR && ::WSAGetLastError() != WSA_IO_PENDING) {
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
            }
        }

        void async_send_to(const void *buf, std::size_t len, message_flags_t flags, const raw_endpoint &dest,
                           io_context::executor_type executor, completion_op *op) noexcept override {
            bind_to_iocp(executor);
            auto *iop = new socket_iocp_op(op, executor);
            WSABUF wb{static_cast<ULONG>(len), const_cast<char *>(static_cast<const char *>(buf))};
            DWORD sent = 0;

            int ret = ::WSASendTo(sock_, &wb, 1, &sent, static_cast<DWORD>(flags), reinterpret_cast<const ::sockaddr *>(dest.data),
                                  static_cast<int>(dest.size), &iop->overlapped, nullptr);
            if (ret == SOCKET_ERROR && ::WSAGetLastError() != WSA_IO_PENDING) {
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
            }
        }

        void async_receive_from(void *buf, std::size_t len, message_flags_t flags, raw_endpoint &sender,
                                io_context::executor_type executor, completion_op *op) noexcept override {
            bind_to_iocp(executor);
            auto *iop = new socket_iocp_op(op, executor);
            WSABUF wb{static_cast<ULONG>(len), static_cast<char *>(buf)};
            DWORD recvd = 0;
            DWORD f = static_cast<DWORD>(flags);
            from_len_ = static_cast<int>(sizeof(sender.data));
            int ret = ::WSARecvFrom(sock_, &wb, 1, &recvd, &f, reinterpret_cast<::sockaddr *>(sender.data), &from_len_,
                                    &iop->overlapped, nullptr);
            if (ret == SOCKET_ERROR && ::WSAGetLastError() != WSA_IO_PENDING) {
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
            }
        }

        void async_accept(raw_endpoint *peer_ep, io_context::executor_type executor, completion_op *op) noexcept override {
            bind_to_iocp(executor);
            auto *iop = new socket_iocp_op(op, executor);
            SOCKET client = ::WSASocketW(af_, type_, proto_, nullptr, 0, WSA_FLAG_OVERLAPPED);
            if (client == INVALID_SOCKET) {
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
                return;
            }
            ::ZeroMemory(&iop->overlapped, sizeof(OVERLAPPED));
            iop->type = socket_iocp_op::op_type::accept;
            iop->sock = sock_; // listen socket
            iop->associated_handle = reinterpret_cast<HANDLE>(client); // accept socket
            DWORD bytes_recv = 0;
            static thread_local std::uint8_t addr_buf[256]{};
            BOOL ok =
                ::AcceptEx(sock_, client, addr_buf, 0, sizeof(addr_buf) / 2, sizeof(addr_buf) / 2, &bytes_recv, &iop->overlapped);
            if (!ok && ::WSAGetLastError() != ERROR_IO_PENDING) {
                ::closesocket(client);
                delete iop;
                win32_socket_proxy{executor}.post_immediate_completion(op, false);
            }
        }

        void async_wait(wait_type w, io_context::executor_type executor, completion_op *op) noexcept override {
            (void) w;
            win32_socket_proxy{executor}.post_immediate_completion(op, false);
            
        }

    private:
        void bind_to_iocp(io_context::executor_type executor) noexcept {
            if (!bound_to_iocp_) {
                utility::ignore = win32_socket_proxy{executor}.associate_handle(nullptr, static_cast<std::uintptr_t>(sock_), nullptr);
                bound_to_iocp_ = true;
            }
        }

        LPFN_CONNECTEX get_connect_ex() noexcept {
            LPFN_CONNECTEX fn = nullptr;
            GUID guid = WSAID_CONNECTEX;
            DWORD bytes = 0;
            ::WSAIoctl(sock_, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid), &fn, sizeof(fn), &bytes, nullptr, nullptr);
            return fn;
        }

        SOCKET sock_{INVALID_SOCKET};
        int af_{0};
        int type_{0};
        int proto_{0};
        int from_len_{0};
        bool bound_to_iocp_{false};
    };

    core::memory::nebula_ptr<socket_impl_base> create_socket_impl() {
        return core::memory::make_nebula<win_socket_impl>();
    }
}