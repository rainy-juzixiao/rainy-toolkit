#include <rainy/core/platform.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>

#include <cerrno>
#include <climits>
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

#if RAINY_USING_WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#if RAINY_HAS_OPENSSL
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#endif

namespace rainy::foundation::io::net::implements {
    namespace {

#if RAINY_USING_WINDOWS
        using socket_length = int;
        using poll_fd = WSAPOLLFD;
#else
        using socket_length = socklen_t;
        using poll_fd = pollfd;
#endif

        std::error_code initialize_sockets() noexcept {
#if RAINY_USING_WINDOWS
            static const int status = [] {
                WSADATA data{};
                return WSAStartup(MAKEWORD(2, 2), &data);
            }();
            return {status, std::system_category()};
#else
            return {};
#endif
        }

        std::error_code socket_error() noexcept {
#if RAINY_USING_WINDOWS
            switch (const int code = WSAGetLastError(); code) {
                case WSAEWOULDBLOCK:
                    return std::make_error_code(std::errc::operation_would_block);
                case WSAEINPROGRESS:
                    return std::make_error_code(std::errc::operation_in_progress);
                case WSAEINTR:
                    return std::make_error_code(std::errc::interrupted);
                default:
                    return {code, std::system_category()};
            }
#else
            return {errno, std::generic_category()};
#endif
        }

        void close_socket(native_socket_t socket) noexcept {
            if (socket == invalid_socket_value) {
                return;
            }
#if RAINY_USING_WINDOWS
            closesocket(socket);
#else
            ::close(socket);
#endif
        }

        bool set_nonblocking(native_socket_t socket) noexcept {
#if RAINY_USING_WINDOWS
            unsigned long enabled = 1;
            return ioctlsocket(socket, FIONBIO, &enabled) == 0;
#else
#if defined(SO_NOSIGPIPE)
            const int enabled = 1;
            if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0) {
                return false;
            }
#endif
            return fcntl(socket, F_SETFL, O_NONBLOCK) == 0 && fcntl(socket, F_SETFD, FD_CLOEXEC) == 0;
#endif
        }

        int poll_socket(poll_fd &fd, int timeout) noexcept {
#if RAINY_USING_WINDOWS
            return WSAPoll(&fd, 1, timeout);
#else
            return ::poll(&fd, 1, timeout);
#endif
        }

        bool retryable(const std::error_code &error) noexcept {
            return error == std::errc::operation_would_block || error == std::errc::resource_unavailable_try_again ||
                   error == std::errc::operation_in_progress || error == std::errc::interrupted;
        }

        std::error_code check(deadline limit, const core::concurrency::atomic<bool> *cancel) noexcept {
            if (cancel && cancel->load()) {
                return std::make_error_code(std::errc::operation_canceled);
            }
            if (clock::now() >= limit) {
                return std::make_error_code(std::errc::timed_out);
            }
            return {};
        }

        std::error_code wait_socket(native_socket_t socket, short events, deadline limit,
                                    const core::concurrency::atomic<bool> *cancel) noexcept {
            for (;;) {
                if (auto error = check(limit, cancel)) {
                    return error;
                }
                auto timeout = limit == (deadline::max)() ? std::chrono::milliseconds(INT_MAX)
                                                        : std::chrono::ceil<std::chrono::milliseconds>(limit - clock::now());
                timeout =
                    (core::algorithm::min) (timeout, cancel ? std::chrono::milliseconds{20} : std::chrono::milliseconds(INT_MAX));
                poll_fd fd{socket, events, 0};
                const int result =
                    poll_socket(fd, static_cast<int>((core::algorithm::max) (timeout, std::chrono::milliseconds{0}).count()));
                if (result > 0) {
                    return check(limit, cancel);
                }
                if (result < 0) {
                    const auto error = socket_error();
                    if (error != std::errc::interrupted) {
                        return error;
                    }
                }
            }
        }

        using address_list = core::memory::nebula_ptr<addrinfo, decltype([](addrinfo *list) { freeaddrinfo(list); })>;

        address_list resolve(const core::text::string &host, std::uint16_t port, int flags) {
            addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            hints.ai_protocol = IPPROTO_TCP;
            hints.ai_flags = flags | AI_NUMERICSERV;
            char service[6]{};
            const auto converted = core::text::to_chars(service, service + sizeof(service) - 1, port);
            *converted.ptr = '\0';
            addrinfo *addresses = nullptr;
            if (getaddrinfo(host.empty() ? nullptr : host.c_str(), service, &hints, &addresses) != 0) {
                return {};
            }
            return address_list{addresses};
        }

        struct lookup {
            foundation::concurrency::mutex mutex;
            foundation::concurrency::condition_variable ready;
            address_list addresses;
            bool done{false};
        };

        address_list resolve_until(const core::text::string &host, std::uint16_t port, deadline limit, std::error_code &error) {
            if (auto addresses = resolve(host, port, AI_NUMERICHOST)) {
                return addresses;
            }
            if ((error = check(limit, nullptr))) {
                return {};
            }

            // A system resolver call can outlive the caller. Limit outstanding calls and give
            // each worker its own state so a timed-out caller can return immediately.
            static core::concurrency::atomic<unsigned int> outstanding{0};
            if (outstanding.fetch_add(1) >= 32) {
                outstanding.fetch_sub(1);
                error = std::make_error_code(std::errc::resource_unavailable_try_again);
                return {};
            }

            bool started = false;
            try {
                auto state = core::memory::make_shared<lookup>();
                foundation::concurrency::thread worker(foundation::concurrency::thread::policy::auto_detach, [state, host, port] {
                    address_list addresses;
                    try {
                        addresses = resolve(host, port, 0);
                    } catch (...) {
                    }
                    {
                        foundation::concurrency::unique_lock lock(state->mutex);
                        state->addresses = utility::move(addresses);
                        state->done = true;
                    }
                    state->ready.notify_one();
                    outstanding.fetch_sub(1);
                });
                started = true;
                foundation::concurrency::unique_lock lock(state->mutex);
                if (limit == (deadline::max)()) {
                    state->ready.wait(lock, [&] { return state->done; });
                } else if (!state->ready.wait_until(lock, limit, [&] { return state->done; })) {
                    lock.unlock();
                    worker.detach();
                    error = std::make_error_code(std::errc::timed_out);
                    return {};
                }
                lock.unlock();
                worker.join();
                if (!state->addresses) {
                    error = std::make_error_code(std::errc::host_unreachable);
                }
                return utility::move(state->addresses);
            } catch (const std::system_error &failure) {
                if (!started) {
                    outstanding.fetch_sub(1);
                }
                error = failure.code();
                return {};
            } catch (...) {
                if (!started) {
                    outstanding.fetch_sub(1);
                }
                throw;
            }
        }

#if RAINY_HAS_OPENSSL
        // OpenSSL's socket BIO does not pass MSG_NOSIGNAL on Linux.
        class suppress_sigpipe {
        public:
            suppress_sigpipe() noexcept {
#if RAINY_USING_LINUX
                sigemptyset(&signals_);
                sigaddset(&signals_, SIGPIPE);
                active_ = pthread_sigmask(SIG_BLOCK, &signals_, &old_) == 0;
                if (active_) {
                    sigset_t pending;
                    was_pending_ = sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1;
                }
#endif
            }

            ~suppress_sigpipe() {
#if RAINY_USING_LINUX
                if (active_) {
                    if (!was_pending_) {
                        const timespec zero{};
                        static_cast<void>(sigtimedwait(&signals_, nullptr, &zero));
                    }
                    pthread_sigmask(SIG_SETMASK, &old_, nullptr);
                }
#endif
            }

        private:
#if RAINY_USING_LINUX
            sigset_t signals_{};
            sigset_t old_{};
            bool active_{false};
            bool was_pending_{false};
#endif
        };

        std::error_code wait_tls(native_socket_t socket, int status, deadline limit,
                                 const core::concurrency::atomic<bool> *cancel) noexcept {
            if (status == SSL_ERROR_WANT_READ || status == SSL_ERROR_WANT_WRITE) {
                return wait_socket(socket, status == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT, limit, cancel);
            }
            return make_error_code(transport_error::tls_failure);
        }

        std::error_code load_identity(ssl::context &context, const core::text::string &certificate, const core::text::string &key,
                                      bool required) {
            if (certificate.empty() && key.empty() && !required) {
                return {};
            }
            auto *native = static_cast<SSL_CTX *>(context.native_handle());
            if (certificate.empty() || key.empty() || SSL_CTX_use_certificate_chain_file(native, certificate.c_str()) != 1 ||
                SSL_CTX_use_PrivateKey_file(native, key.c_str(), SSL_FILETYPE_PEM) != 1 || SSL_CTX_check_private_key(native) != 1) {
                return make_error_code(transport_error::tls_failure);
            }
            return {};
        }

        std::error_code load_trust(ssl::context &context, const core::text::string &ca_file) {
            auto *native = static_cast<SSL_CTX *>(context.native_handle());
            const int status = ca_file.empty() ? SSL_CTX_set_default_verify_paths(native)
                                               : SSL_CTX_load_verify_locations(native, ca_file.c_str(), nullptr);
            return status == 1 ? std::error_code{} : make_error_code(transport_error::tls_failure);
        }
#endif
    }

    deadline after(std::chrono::milliseconds duration) noexcept {
        const auto now = clock::now();
        if (duration <= std::chrono::milliseconds::zero()) {
            return now;
        }
        if (duration >= std::chrono::duration_cast<std::chrono::milliseconds>((deadline::max)() - now)) {
            return (deadline::max)();
        }
        return now + duration;
    }

    std::error_code make_error_code(transport_error error) noexcept {
        class category final : public std::error_category {
        public:
            const char *name() const noexcept override {
                return "rainy.io.network.transport";
            }
            std::string message(int) const override {
                return "TLS failure";
            }
        };
        static const category instance;
        return {static_cast<int>(error), instance};
    }

    deadline_stream::~deadline_stream() {
        close();
    }

    void deadline_stream::set_deadline(deadline limit) noexcept {
        limit_ = limit;
    }

    void deadline_stream::set_read_deadline(deadline idle_limit, std::chrono::milliseconds read_timeout,
                                            const core::concurrency::atomic<bool> &stop) noexcept {
        read_timeout_ = read_timeout;
        limit_ = idle_limit;
        stop_while_idle_ = &stop;
    }

    void deadline_stream::finish_waiting_for_read() noexcept {
        if (stop_while_idle_) {
            stop_while_idle_ = nullptr;
            limit_ = after(read_timeout_);
        }
    }

    void deadline_stream::set_cancel_flag(const core::concurrency::atomic<bool> &cancel) noexcept {
        cancel_ = &cancel;
    }

    std::error_code deadline_stream::check_deadline() const noexcept {
        return check(limit_, stop_while_idle_ ? stop_while_idle_ : cancel_);
    }

    bool deadline_stream::encrypted() const noexcept {
        return tls_ != nullptr;
    }

    core::text::string_view deadline_stream::negotiated_protocol() const noexcept {
#if RAINY_HAS_OPENSSL
        if (tls_) {
            const unsigned char *selected = nullptr;
            unsigned int length = 0;
            SSL_get0_alpn_selected(static_cast<SSL *>(tls_), &selected, &length);
            if (length != 0) {
                return {reinterpret_cast<const char *>(selected), length};
            }
        }
#endif
        return {};
    }

    bool deadline_stream::readable() const noexcept {
#if RAINY_HAS_OPENSSL
        if (tls_ && SSL_pending(static_cast<SSL *>(tls_)) > 0) {
            return true;
        }
#endif
        poll_fd fd{socket_, POLLIN, 0};
        return poll_socket(fd, 0) != 0;
    }

    bool deadline_stream::reusable() const noexcept {
        poll_fd fd{socket_, POLLIN, 0};
#if RAINY_HAS_OPENSSL
        if (tls_ && SSL_pending(static_cast<SSL *>(tls_)) > 0) {
            return false;
        }
#endif
        if (socket_ == invalid_socket_value) {
            return false;
        }
        // TLS may have queued a post-handshake message. SSL_peek processes it
        // without consuming application data and can establish that the peer is still open.
        const int ready = poll_socket(fd, 0);
#if RAINY_HAS_OPENSSL
        if (ready > 0 && tls_ && !(fd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            const suppress_sigpipe guard;
            auto *session = static_cast<SSL *>(tls_);
            char byte;
            ERR_clear_error();
            const int result = SSL_peek(session, &byte, 1);
            return result <= 0 && SSL_get_error(session, result) == SSL_ERROR_WANT_READ;
        }
#endif
        return ready == 0;
    }

    void deadline_stream::interrupt() const noexcept {
#if RAINY_USING_WINDOWS
        ::shutdown(socket_, SD_BOTH);
#else
        ::shutdown(socket_, SHUT_RDWR);
#endif
    }

    void deadline_stream::close() noexcept {
        close(true);
    }

    void deadline_stream::abort() noexcept {
        close(false);
    }

    void deadline_stream::close(bool notify_peer) noexcept {
#if RAINY_HAS_OPENSSL
        if (tls_) {
            const suppress_sigpipe guard;
            auto *session = static_cast<SSL *>(tls_);
            if (notify_peer && SSL_is_init_finished(session)) {
                static_cast<void>(SSL_shutdown(session));
            }
            SSL_free(session);
            tls_ = nullptr;
        }
#else
        static_cast<void>(notify_peer);
#endif
        close_socket(utility::exchange(socket_, invalid_socket_value));
    }

    std::error_code deadline_stream::connect(const core::text::string &host, std::uint16_t port) {
        if (auto error = initialize_sockets()) {
            return error;
        }
        if (auto error = check_deadline()) {
            return error;
        }
        std::error_code error;
        auto addresses = resolve_until(host, port, limit_, error);
        for (auto *candidate = addresses.get(); candidate; candidate = candidate->ai_next) {
            if ((error = check_deadline())) {
                return error;
            }
            socket_ = ::socket(candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
            if (socket_ == invalid_socket_value) {
                continue;
            }
            if (set_nonblocking(socket_)) {
                if (::connect(socket_, candidate->ai_addr, static_cast<socket_length>(candidate->ai_addrlen)) == 0) {
                    return check_deadline();
                }
                if (retryable(socket_error())) {
#if RAINY_USING_WINDOWS
                    // Leave time to try the next resolved address when an IPv6 connection never becomes ready.
                    const auto attempt_limit = candidate->ai_next
                                                   ? (core::algorithm::min)(limit_, clock::now() + std::chrono::milliseconds{250})
                                                   : limit_;
                    error = wait_socket(socket_, POLLOUT, attempt_limit, cancel_);
#else
                    error = wait_socket(socket_, POLLOUT, limit_, cancel_);
#endif
                    int status = 0;
                    socket_length size = sizeof(status);
                    if (!error && getsockopt(socket_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&status), &size) == 0 &&
                        status == 0) {
                        return {};
                    }
                }
            }
            close();
        }
        return error ? error : std::make_error_code(std::errc::not_connected);
    }

    std::error_code deadline_stream::handshake(ssl::context &context, const core::text::string &name, bool verify_hostname,
                                               core::text::string_view expected_protocol) {
#if RAINY_HAS_OPENSSL
        auto *session = SSL_new(static_cast<SSL_CTX *>(context.native_handle()));
        tls_ = session;
        if (!session || SSL_set_fd(session, static_cast<int>(socket_)) != 1) {
            return make_error_code(transport_error::tls_failure);
        }
        bool ip = false;
        const bool verify_name_separately = verify_hostname && context.verify_mode() == ssl::verify_mode::none;
        if (context.is_server()) {
            SSL_set_accept_state(session);
        } else {
            SSL_set_connect_state(session);
            unsigned char address_bytes[16];
            ip = inet_pton(AF_INET, name.c_str(), address_bytes) == 1 || inet_pton(AF_INET6, name.c_str(), address_bytes) == 1;
            if ((!ip && !name.empty() && SSL_set_tlsext_host_name(session, name.c_str()) != 1) ||
                (verify_hostname && !verify_name_separately &&
                 (ip ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(session), name.c_str()) : SSL_set1_host(session, name.c_str())) !=
                     1)) {
                return make_error_code(transport_error::tls_failure);
            }
        }

        const suppress_sigpipe guard;
        for (;;) {
            if (const auto error = check_deadline()) {
                return error;
            }
            ERR_clear_error();
            const int status = SSL_do_handshake(session);
            if (status == 1) {
                if (verify_name_separately) {
                    auto *certificate = SSL_get0_peer_certificate(session);
                    if (!certificate || (ip ? X509_check_ip_asc(certificate, name.c_str(), 0)
                                            : X509_check_host(certificate, name.c_str(), name.size(), 0, nullptr)) != 1) {
                        return make_error_code(transport_error::tls_failure);
                    }
                }
                const unsigned char *protocol = nullptr;
                unsigned int length = 0;
                SSL_get0_alpn_selected(session, &protocol, &length);
                if (length && !expected_protocol.empty() &&
                    core::text::string_view{reinterpret_cast<const char *>(protocol), length} != expected_protocol) {
                    return std::make_error_code(std::errc::protocol_not_supported);
                }
                return check_deadline();
            }
            if (const auto error = wait_tls(socket_, SSL_get_error(session, status), limit_, cancel_)) {
                return error;
            }
        }
#else
        static_cast<void>(context);
        static_cast<void>(name);
        static_cast<void>(verify_hostname);
        static_cast<void>(expected_protocol);
        return make_error_code(transport_error::tls_failure);
#endif
    }

    io_count deadline_stream::transfer(void *buffer, io_count size, bool write, std::error_code &error) noexcept {
        const auto count = static_cast<int>((core::algorithm::min) (size, static_cast<io_count>(INT_MAX)));
        for (;;) {
            if ((error = check_deadline())) {
                return 0;
            }
#if RAINY_HAS_OPENSSL
            if (tls_) {
                const suppress_sigpipe guard;
                auto *session = static_cast<SSL *>(tls_);
                ERR_clear_error();
                const int result = write ? SSL_write(session, buffer, count) : SSL_read(session, buffer, count);
                if (result > 0) {
                    return static_cast<io_count>(result);
                }
                const int status = SSL_get_error(session, result);
                if (!write && status == SSL_ERROR_ZERO_RETURN) {
                    return 0;
                }
                if ((error = wait_tls(socket_, status, limit_, stop_while_idle_ ? stop_while_idle_ : cancel_))) {
                    return 0;
                }
                continue;
            }
#endif
#if defined(MSG_NOSIGNAL)
            constexpr int send_flags = MSG_NOSIGNAL;
#else
            constexpr int send_flags = 0;
#endif
            const auto result = write ? ::send(socket_, static_cast<const char *>(buffer), count, send_flags)
                                      : ::recv(socket_, static_cast<char *>(buffer), count, 0);
            if (result >= 0) {
                return static_cast<io_count>(result);
            }
            error = socket_error();
            if (!retryable(error)) {
                return 0;
            }
            if ((error = wait_socket(socket_, write ? POLLOUT : POLLIN, limit_, stop_while_idle_ ? stop_while_idle_ : cancel_))) {
                return 0;
            }
        }
    }

    io_count deadline_stream::read_some(foundation::io::mutable_buffer buffer, std::error_code &error) noexcept {
        const auto count = transfer(buffer.data(), buffer.size(), false, error);
        if (count != 0) {
            finish_waiting_for_read();
        }
        return count;
    }

    io_count deadline_stream::write_some(foundation::io::const_buffer buffer, std::error_code &error) noexcept {
        return transfer(const_cast<void *>(static_cast<const void *>(buffer.data())), buffer.size(), true, error);
    }

    deadline_listener::~deadline_listener() {
        close();
    }

    bool deadline_listener::is_open() const noexcept {
        return socket_ != invalid_socket_value;
    }

    void deadline_listener::close() noexcept {
        close_socket(utility::exchange(socket_, invalid_socket_value));
    }

    std::error_code deadline_listener::bind(const transport_address &requested, transport_address &bound) {
        if (auto error = initialize_sockets()) {
            return error;
        }
        auto addresses = resolve(requested.host, requested.port, AI_PASSIVE);
        if (!addresses) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        std::error_code error = std::make_error_code(std::errc::address_not_available);
        for (auto *candidate = addresses.get(); candidate; candidate = candidate->ai_next) {
            socket_ = ::socket(candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
            if (socket_ == invalid_socket_value) {
                error = socket_error();
                continue;
            }
            const int enabled = 1;
#if RAINY_USING_WINDOWS
            setsockopt(socket_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&enabled), sizeof(enabled));
#else
            setsockopt(socket_, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled));
#endif
            if (!set_nonblocking(socket_) ||
                ::bind(socket_, candidate->ai_addr, static_cast<socket_length>(candidate->ai_addrlen)) != 0 ||
                ::listen(socket_, SOMAXCONN) != 0) {
                error = socket_error();
                close();
                continue;
            }
            sockaddr_storage local{};
            socket_length length = sizeof(local);
            char host[NI_MAXHOST]{};
            if (getsockname(socket_, reinterpret_cast<sockaddr *>(&local), &length) != 0 ||
                getnameinfo(reinterpret_cast<sockaddr *>(&local), length, host, sizeof(host), nullptr, 0, NI_NUMERICHOST) != 0) {
                close();
                return std::make_error_code(std::errc::address_not_available);
            }
            const auto port = local.ss_family == AF_INET ? reinterpret_cast<const sockaddr_in *>(&local)->sin_port
                                                         : reinterpret_cast<const sockaddr_in6 *>(&local)->sin6_port;
            bound = {host, ntohs(port)};
            return {};
        }
        return error;
    }

    std::error_code deadline_listener::accept(deadline_stream &stream, const core::concurrency::atomic<bool> &stop, deadline limit) {
        for (;;) {
            if (const auto error = wait_socket(socket_, POLLIN, limit, &stop)) {
                return error;
            }
            const auto socket = ::accept(socket_, nullptr, nullptr);
            if (socket != invalid_socket_value) {
                if (!set_nonblocking(socket)) {
                    const auto error = socket_error();
                    close_socket(socket);
                    return error;
                }
                stream.close();
                stream.socket_ = socket;
                return {};
            }
            const auto error = socket_error();
            if (!retryable(error) && error != std::errc::connection_aborted) {
                return error;
            }
        }
    }

    std::error_code load_tls_identity(ssl::context &context, const core::text::string &certificate, const core::text::string &key,
                                      bool required) {
#if RAINY_HAS_OPENSSL
        return load_identity(context, certificate, key, required);
#else
        static_cast<void>(context);
        static_cast<void>(certificate);
        static_cast<void>(key);
        static_cast<void>(required);
        return make_error_code(transport_error::tls_failure);
#endif
    }

    std::error_code load_tls_trust(ssl::context &context, const core::text::string &ca_file) {
#if RAINY_HAS_OPENSSL
        return load_trust(context, ca_file);
#else
        static_cast<void>(context);
        static_cast<void>(ca_file);
        return make_error_code(transport_error::tls_failure);
#endif
    }
}
