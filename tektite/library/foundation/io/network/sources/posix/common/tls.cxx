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
#include <rainy/foundation/io/network/implements/ssl_impl.hpp>

#if RAINY_HAS_OPENSSL
#include <rainy/foundation/io/network/implements/alpn_protocols.hpp>
#include <cstring>
#include <cerrno>
#include <fcntl.h>
#include <iostream>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <vector>

#if RAINY_USING_MACOS
#include <sys/event.h>
#include <sys/select.h> // NOLINT
#include <sys/time.h>
#elif RAINY_USING_LINUX
#include <liburing.h>
#include <poll.h>
#include <sys/eventfd.h>
#endif

namespace rainy::foundation::io::net::implements {
    struct common_ssl_socket_proxy : io_context::executor_type {
        using executor_type::associate_handle;
        using executor_type::post_immediate_completion;
    };

    struct openssl_global_guard {
        openssl_global_guard() {
            SSL_library_init();
            SSL_load_error_strings();
            OpenSSL_add_all_algorithms();
        }

        ~openssl_global_guard() {
            ERR_free_strings();
            EVP_cleanup();
        }
    };

    void ensure_openssl_init() {
        static openssl_global_guard guard;
        (void) guard;
    }

    static std::error_code openssl_ec(const int ret) noexcept { // NOLINT
        // NOLINTBEGIN
        if (ret > 0) {
            return {};
        }
        // NOLINTEND
        switch (const int err = SSL_get_error(nullptr, ret)) {
            case SSL_ERROR_WANT_READ:
            case SSL_ERROR_WANT_WRITE:
                return std::make_error_code(std::errc::resource_unavailable_try_again);
            case SSL_ERROR_SYSCALL:
                if (ERR_peek_error() == 0) {
                    return std::make_error_code(std::errc::connection_reset);
                }
                return std::make_error_code(std::errc::io_error);
            case SSL_ERROR_SSL:
                return {static_cast<int>(-ERR_get_error()), std::system_category()};
            case SSL_ERROR_ZERO_RETURN:
                return {};
            default:
                return {-err, std::system_category()};
        }
    }

    static std::error_code openssl_ec(const SSL *ssl, const int ret) noexcept {
        if (ret > 0) {
            return {};
        }
        switch (const int err = SSL_get_error(ssl, ret)) {
            case SSL_ERROR_WANT_READ:
            case SSL_ERROR_WANT_WRITE:
                return std::make_error_code(std::errc::resource_unavailable_try_again);
            case SSL_ERROR_ZERO_RETURN:
                return {}; // 正常 close_notify
            case SSL_ERROR_SYSCALL:
                if (ERR_peek_error() == 0) {
                    return std::make_error_code(std::errc::connection_reset);
                }
                return std::make_error_code(std::errc::io_error);
            case SSL_ERROR_SSL: {
                return {static_cast<int>(-ERR_get_error()), std::system_category()};
            }
            default:
                return {-err, std::system_category()};
        }
    }

    class ssl_context_impl : public ssl_context_impl_base {
    public:
        ssl_context_impl() {
            ensure_openssl_init();
        }

        ~ssl_context_impl() override {
            if (ssl_ctx_) {
                SSL_CTX_free(ssl_ctx_);
            }
        }

        std::error_code init(const ssl::method mtd) noexcept override {
            method_ = mtd;
            const SSL_METHOD *ssl_method = nullptr;
            switch (mtd) {
                case ssl::method::tls_client:
                case ssl::method::tlsv13_client:
                case ssl::method::tlsv12_client:
                    ssl_method = TLS_client_method();
                    break;
                case ssl::method::tls_server:
                case ssl::method::tlsv13_server:
                case ssl::method::tlsv12_server:
                    ssl_method = TLS_server_method();
                    break;
                default:
                    return std::make_error_code(std::errc::invalid_argument);
            }
            ssl_ctx_ = SSL_CTX_new(ssl_method);
            if (!ssl_ctx_) {
                return openssl_ec(-1);
            }
            SSL_CTX_set_options(ssl_ctx_, SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3 | SSL_OP_NO_COMPRESSION);
            if (mtd == ssl::method::tlsv13_client || mtd == ssl::method::tlsv13_server) {
                SSL_CTX_set_options(ssl_ctx_, SSL_OP_NO_TLSv1_2);
                SSL_CTX_set_min_proto_version(ssl_ctx_, TLS1_3_VERSION);
                SSL_CTX_set_max_proto_version(ssl_ctx_, TLS1_3_VERSION);
            } else if (mtd == ssl::method::tlsv12_client || mtd == ssl::method::tlsv12_server) {
                SSL_CTX_set_options(ssl_ctx_, SSL_OP_NO_TLSv1_3);
                SSL_CTX_set_min_proto_version(ssl_ctx_, TLS1_2_VERSION);
                SSL_CTX_set_max_proto_version(ssl_ctx_, TLS1_2_VERSION);
            }
            return {};
        }

        std::error_code set_options(const uint64_t options) noexcept override {
            options_ = options;
            if (ssl_ctx_) {
                SSL_CTX_set_options(ssl_ctx_, options);
            }
            return {};
        }

        std::error_code set_verify_mode(ssl::verify_mode mode) noexcept override {
            verify_mode_ = mode;
            if (ssl_ctx_) {
                int ssl_mode = SSL_VERIFY_NONE;
                if (static_cast<int>(mode) & static_cast<int>(ssl::verify_mode::peer)) {
                    ssl_mode = SSL_VERIFY_PEER;
                    if (static_cast<int>(mode) & static_cast<int>(ssl::verify_mode::fail_if_no_peer_cert)) {
                        ssl_mode |= SSL_VERIFY_FAIL_IF_NO_PEER_CERT;
                    }
                }
                SSL_CTX_set_verify(ssl_ctx_, ssl_mode, nullptr);
            }
            return {};
        }

        std::error_code set_verify_depth(const int depth) noexcept override {
            verify_depth_ = depth;
            if (ssl_ctx_) {
                SSL_CTX_set_verify_depth(ssl_ctx_, depth);
            }
            return {};
        }

        RAINY_NODISCARD ssl::verify_mode verify_mode() const noexcept override {
            return verify_mode_;
        }

        int verify_depth() noexcept override {
            return verify_depth_;
        }

        std::error_code set_cipher_list(const char *ciphers) noexcept override {
            if (!ciphers || !ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            cipher_list_ = ciphers;
            if (SSL_CTX_set_cipher_list(ssl_ctx_, ciphers) != 1) {
                return openssl_ec(-1);
            }
            return {};
        }

        std::error_code set_alpn_protos(const core::collections::vector<text::string> &protos) noexcept override {
            if (!ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            const bool server = is_server();
            const auto error = alpn_.configure(protos, [&](const alpn_protocols::wire_list &wire) -> std::error_code {
                if (!server && SSL_CTX_set_alpn_protos(ssl_ctx_, wire.empty() ? nullptr : wire.data(),
                                                       static_cast<unsigned int>(wire.size())) != 0) {
                    return std::make_error_code(std::errc::not_enough_memory);
                }
                return {};
            });
            if (!error && server) {
                SSL_CTX_set_alpn_select_cb(ssl_ctx_, alpn_.wire().empty() ? nullptr : select_alpn_protocol, &alpn_);
            }
            return error;
        }

        std::error_code apply_client_alpn(SSL *session) const noexcept {
            const auto &wire = alpn_.wire();
            if (SSL_set_alpn_protos(session, wire.empty() ? nullptr : wire.data(), static_cast<unsigned int>(wire.size())) != 0) {
                return std::make_error_code(std::errc::not_enough_memory);
            }
            return {};
        }

        std::error_code use_certificate_file(const char *path, const char * /*password*/) noexcept override { // NOLINT
            cert_file_ = path ? path : "";
            if (!core::layer::exists_native(cert_file_.c_str())) {
                return std::make_error_code(std::errc::no_such_file_or_directory);
            }
            return {};
        }

        std::error_code use_certificate_chain_file(const char *path) noexcept override {
            if (!path || !ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            if (SSL_CTX_use_certificate_chain_file(ssl_ctx_, path) != 1) {
                return openssl_ec(-1);
            }
            return {};
        }

        std::error_code use_private_key_file(const char *path, const char *password) noexcept override { // NOLINT
            key_file_ = path ? path : "";
            key_password_ = password ? password : "";

            if (!cert_file_.empty() && !key_file_.empty() && ssl_ctx_) {
                return load_cert_key();
            }
            return {};
        }

        std::error_code use_certificate_buffer(const void *data, const std::size_t size) noexcept override {
            if (!data || size == 0 || !ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }

            BIO *bio = BIO_new_mem_buf(data, static_cast<int>(size));
            if (!bio) {
                return openssl_ec(-1);
            }

            X509 *cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
            BIO_free(bio);

            if (!cert) {
                return openssl_ec(-1);
            }

            if (SSL_CTX_use_certificate(ssl_ctx_, cert) != 1) {
                X509_free(cert);
                return openssl_ec(-1);
            }

            X509_free(cert);
            return {};
        }

        std::error_code use_system_store() noexcept override {
            if (!ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            if (SSL_CTX_set_default_verify_paths(ssl_ctx_) != 1) {
                return openssl_ec(-1);
            }
            return {};
        }

        std::error_code set_session_cache_size(const std::size_t size) noexcept override {
            session_cache_size_ = size;
            if (ssl_ctx_) {
                SSL_CTX_sess_set_cache_size(ssl_ctx_, size);
            }
            return {};
        }

        void *native_handle() noexcept override {
            return ssl_ctx_;
        }

        RAINY_NODISCARD SSL_CTX *ssl_ctx() const noexcept {
            return ssl_ctx_;
        }

        RAINY_NODISCARD ssl::method method() const noexcept {
            return method_;
        }

        RAINY_NODISCARD int verify_depth() const noexcept {
            return verify_depth_;
        }

        RAINY_NODISCARD const core::collections::vector<text::string> &alpn_protos() const noexcept override {
            return alpn_.protocols();
        }

        std::error_code add_verify_path(const char *path) noexcept override { // NOLINT
            if (!path || !ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }

            struct stat st{};
            if (stat(path, &st) != 0) {
                return std::make_error_code(std::errc::no_such_file_or_directory);
            }

            int ret = 0;
            if (S_ISDIR(st.st_mode)) {
                ret = SSL_CTX_load_verify_locations(ssl_ctx_, nullptr, path);
            } else {
                ret = SSL_CTX_load_verify_locations(ssl_ctx_, path, nullptr);
            }

            if (ret != 1) {
                return openssl_ec(-1);
            }

            verify_paths_.push_back(text::string(path));
            return {};
        }

        std::error_code use_windows_store(const char *store_name) noexcept override {
            // OpenSSL 不直接支持 Windows 证书存储，需要手动实现
            return std::make_error_code(std::errc::not_supported);
        }

        std::error_code use_linux_store(const char *store_path) noexcept override { // NOLINT
            if (!ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }

            const char *ca_path = store_path;
            if (!store_path || store_path[0] == '\0') {
                constexpr const char *default_paths[] = {"/etc/ssl/certs", "/etc/pki/tls/certs", "/usr/local/share/ca-certificates",
                                                         "/usr/share/ca-certificates"};

                for (const char *default_path: default_paths) {
                    struct stat st{};
                    if (stat(default_path, &st) == 0 && S_ISDIR(st.st_mode)) {
                        ca_path = default_path;
                        break;
                    }
                }
            }

            if (SSL_CTX_set_default_verify_paths(ssl_ctx_) == 1) {
                return {};
            }

            if (SSL_CTX_load_verify_locations(ssl_ctx_, nullptr, ca_path) != 1) {
                return openssl_ec(-1);
            }

            verify_paths_.push_back(text::string(ca_path));
            return {};
        }

        void *native_credentials() noexcept override {
            return ssl_ctx_;
        }

        RAINY_NODISCARD bool is_server() const noexcept override {
            return method_ == ssl::method::tls_server || method_ == ssl::method::tlsv12_server ||
                   method_ == ssl::method::tlsv13_server;
        }

    private:
        std::error_code load_cert_key() noexcept { // NOLINT
            // NOLINTBEGIN
            if (!ssl_ctx_) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            // NOLINTEND
            // 加载证书
            if (SSL_CTX_use_certificate_file(ssl_ctx_, cert_file_.c_str(), SSL_FILETYPE_PEM) != 1) {
                return openssl_ec(-1);
            }
            // 加载私钥
            if (!key_password_.empty()) {
                SSL_CTX_set_default_passwd_cb_userdata(ssl_ctx_, const_cast<char *>(key_password_.c_str()));
            }
            if (SSL_CTX_use_PrivateKey_file(ssl_ctx_, key_file_.c_str(), SSL_FILETYPE_PEM) != 1) {
                return openssl_ec(-1);
            }
            // 验证私钥
            if (SSL_CTX_check_private_key(ssl_ctx_) != 1) {
                return openssl_ec(-1);
            }
            return {};
        }

        SSL_CTX *ssl_ctx_{nullptr};
        ssl::method method_{ssl::method::tls_client};
        ssl::verify_mode verify_mode_{ssl::verify_mode::none};
        int verify_depth_{9};
        uint64_t options_{0};
        std::size_t session_cache_size_{0};
        text::string cipher_list_;
        text::string cert_file_;
        text::string key_file_;
        text::string key_password_;
        static int select_alpn_protocol(SSL *, const unsigned char **out, unsigned char *out_length,
                                        const unsigned char *peer, unsigned int peer_length, void *argument) noexcept {
            const auto &wire = static_cast<const alpn_protocols *>(argument)->wire();
            unsigned char *selected = nullptr;
            if (SSL_select_next_proto(&selected, out_length, wire.data(), static_cast<unsigned int>(wire.size()), peer, peer_length) !=
                OPENSSL_NPN_NEGOTIATED) {
                return SSL_TLSEXT_ERR_NOACK;
            }
            *out = selected;
            return SSL_TLSEXT_ERR_OK;
        }

        alpn_protocols alpn_;
        core::collections::vector<text::string> verify_paths_;
    };

    struct ssl_context_deleter {
        void operator()(SSL_CTX *context) const noexcept {
            SSL_CTX_free(context);
        }
    };

    class ssl_stream_impl final : public ssl_stream_impl_base {
    public:
        ssl_stream_impl() = default;

        ~ssl_stream_impl() override {
            destroy_session();
        }

        std::error_code attach(const native_socket_t sock, const bool is_server) noexcept override {
            if (sock == invalid_socket_value) {
                return std::make_error_code(std::errc::bad_file_descriptor);
            }
            destroy_session();
            socket_fd_ = sock;
            is_server_ = is_server;

            SSL_CTX *raw_ctx = nullptr;
            if (pending_ctx_) {
                raw_ctx = pending_ctx_->ssl_ctx();
            } else {
                owned_ctx_.reset(SSL_CTX_new(TLS_method()));
                if (!owned_ctx_) {
                    return openssl_ec(ssl_, -1);
                }
                SSL_CTX_set_default_verify_paths(owned_ctx_.get());
                raw_ctx = owned_ctx_.get();
            }

            ssl_ = SSL_new(raw_ctx);
            if (!ssl_) {
                return openssl_ec(ssl_, -1);
            }
            if (is_server) {
                SSL_set_accept_state(ssl_);
            } else {
                SSL_set_connect_state(ssl_);
            }
            SSL_set_fd(ssl_, static_cast<int>(sock));

            if (pending_ctx_) {
                return apply_context_internal(pending_ctx_);
            }
            return {};
        }

        std::error_code apply_context(ssl_context_impl_base *ctx) noexcept override {
            pending_ctx_ = static_cast<ssl_context_impl *>(ctx);
            if (ssl_) {
                return apply_context_internal(static_cast<ssl_context_impl *>(ctx));
            }
            return {};
        }

        RAINY_NODISCARD native_socket_t underlying_socket() const noexcept override {
            return socket_fd_;
        }

        std::error_code handshake() noexcept override {
            if (!ssl_) {
                return std::make_error_code(std::errc::not_connected);
            }

            const int flags = ::fcntl(socket_fd_, F_GETFL, 0);
            ::fcntl(socket_fd_, F_SETFL, flags & ~O_NONBLOCK);

            int ret = 0;
            // NOLINTBEGIN
            do {
                ret = is_server_ ? SSL_accept(ssl_) : SSL_connect(ssl_);
            } while (ret < 0 && SSL_get_error(ssl_, ret) == SSL_ERROR_WANT_READ);
            // NOLINTEND
            ::fcntl(socket_fd_, F_SETFL, flags);

            if (ret == 1) {
                handshaked_ = true;
                reset_operation();
                return {};
            }
            return openssl_ec(ssl_, ret);
        }

        void async_handshake(io_context::executor_type executor, completion_op *op) noexcept override {
            if (!ssl_ || !op) {
                if (op) {
                    op->complete(io::implements::op_result{nullptr, 0, ENOTCONN}, false);
                }
                return;
            }
            pending_op_ = ssl_operation_type::handshake;
            const int ret = is_server_ ? SSL_accept(ssl_) : SSL_connect(ssl_);
            if (ret == 1) {
                handshaked_ = true;
                reset_operation();
                op->complete({}, false);
                return;
            }
            if (const int err = SSL_get_error(ssl_, ret); err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                wants_retry_ = true;
                wants_read_ = (err == SSL_ERROR_WANT_READ);
                wants_write_ = (err == SSL_ERROR_WANT_WRITE);
                auto *wait_op = new ssl_wait_op(this, executor, op, ssl_operation_type::handshake);
                common_ssl_socket_proxy{executor}.associate_handle(wait_op, static_cast<std::uintptr_t>(socket_fd_), nullptr);
                if (!wait_op->io_handle) {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, EBADF}, false);
                    return;
                }
#if RAINY_USING_MACOS
                {
                    char probe = 0;
                    const ssize_t r = ::recv(socket_fd_, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        delete wait_op;
                        op->complete(io::implements::op_result{nullptr, 0, ECONNRESET}, false);
                        return;
                    }
                }
                short filter = wants_read_ ? EVFILT_READ : EVFILT_WRITE;
                struct kevent ev;
                EV_SET(&ev, socket_fd_, filter, EV_ADD | EV_ONESHOT, 0, 0, wait_op);
                int kq = static_cast<int>(reinterpret_cast<std::uintptr_t>(wait_op->io_handle));
                if (::kevent(kq, &ev, 1, nullptr, 0, nullptr) != 0) {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, errno}, false);
                    return;
                }
#elif RAINY_USING_LINUX
                auto *ring = static_cast<io_uring *>(wait_op->io_handle);
                if (io_uring_sqe *sqe = io_uring_get_sqe(ring); sqe) {
                    const unsigned poll_mask = wants_read_ ? POLLIN : POLLOUT;
                    io_uring_prep_poll_add(sqe, socket_fd_, poll_mask);
                    io_uring_sqe_set_data(sqe, wait_op);
                    io_uring_submit(ring);
                } else {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, EBUSY}, false);
                }
#endif
            } else {
                op->complete(io::implements::op_result{nullptr, 0, openssl_ec(ssl_, ret).value()}, false);
            }
        }

        std::error_code shutdown() noexcept override {
            if (!ssl_) {
                return {};
            }
            int ret = SSL_shutdown(ssl_);
            if (ret == 0) {
                ret = SSL_shutdown(ssl_);
            }
            handshaked_ = false;
            return ret == 1 ? std::error_code{} : openssl_ec(ssl_, ret);
        }

        void async_shutdown(const io_context::executor_type executor, completion_op *op) noexcept override {
            if (!ssl_ || !op) {
                if (op) {
                    op->complete(io::implements::op_result{nullptr, 0, ENOTCONN}, false);
                }
                return;
            }

            pending_op_ = ssl_operation_type::shutdown;
            const int ret = SSL_shutdown(ssl_);

            if (ret == 1) {
                handshaked_ = false;
                op->complete({}, false);
                return;
            }

            if (ret == 0) {
                wants_retry_ = true;
                wants_write_ = true;
                auto *wait_op = new ssl_wait_op(this, executor, op, ssl_operation_type::shutdown);
                common_ssl_socket_proxy{executor}.associate_handle(wait_op, static_cast<std::uintptr_t>(socket_fd_), nullptr);
                if (!wait_op->io_handle) {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, EBADF}, false);
                    return;
                }
#if RAINY_USING_MACOS
                {
                    char probe = 0;
                    const ssize_t r = ::recv(socket_fd_, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        delete wait_op;
                        op->complete(io::implements::op_result{nullptr, 0, ECONNRESET}, false);
                        return;
                    }
                }
                struct kevent ev;
                EV_SET(&ev, socket_fd_, EVFILT_WRITE, EV_ADD | EV_ONESHOT, 0, 0, wait_op);
                int kq = static_cast<int>(reinterpret_cast<std::uintptr_t>(wait_op->io_handle));
                if (::kevent(kq, &ev, 1, nullptr, 0, nullptr) != 0) {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, errno}, false);
                    return;
                }
#elif RAINY_USING_LINUX
                auto *const ring = static_cast<io_uring *>(wait_op->io_handle);
                if (io_uring_sqe *sqe = io_uring_get_sqe(ring)) {
                    io_uring_prep_poll_add(sqe, socket_fd_, POLLOUT);
                    io_uring_sqe_set_data(sqe, wait_op);
                    io_uring_submit(ring);
                } else {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, EBUSY}, false);
                }
#endif
                return;
            }

            if (const int err = SSL_get_error(ssl_, ret); err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                wants_retry_ = true;
                wants_read_ = (err == SSL_ERROR_WANT_READ);
                wants_write_ = (err == SSL_ERROR_WANT_WRITE);
                auto *wait_op = new ssl_wait_op(this, executor, op, ssl_operation_type::shutdown);
                common_ssl_socket_proxy{executor}.associate_handle(wait_op, static_cast<std::uintptr_t>(socket_fd_), nullptr);
                if (!wait_op->io_handle) {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, EBADF}, false);
                    return;
                }
#if RAINY_USING_MACOS
                {
                    char probe = 0;
                    const ssize_t r = ::recv(socket_fd_, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        delete wait_op;
                        op->complete(io::implements::op_result{nullptr, 0, ECONNRESET}, false);
                        return;
                    }
                }
                short filter = wants_read_ ? EVFILT_READ : EVFILT_WRITE;
                struct kevent ev;
                EV_SET(&ev, socket_fd_, filter, EV_ADD | EV_ONESHOT, 0, 0, wait_op);
                int kq = static_cast<int>(reinterpret_cast<std::uintptr_t>(wait_op->io_handle));
                if (::kevent(kq, &ev, 1, nullptr, 0, nullptr) != 0) {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, errno}, false);
                    return;
                }
#elif RAINY_USING_LINUX
                auto *ring = static_cast<io_uring *>(wait_op->io_handle);
                if (io_uring_sqe *sqe = io_uring_get_sqe(ring)) {
                    const unsigned poll_mask = wants_read_ ? POLLIN : POLLOUT;
                    io_uring_prep_poll_add(sqe, socket_fd_, poll_mask);
                    io_uring_sqe_set_data(sqe, wait_op);
                    io_uring_submit(ring);
                } else {
                    delete wait_op;
                    op->complete(io::implements::op_result{nullptr, 0, EBUSY}, false);
                }
#endif
            } else {
                op->complete(io::implements::op_result{nullptr, 0, openssl_ec(ssl_, ret).value()}, false);
            }
        }

        std::ptrdiff_t write_some(const void *buf, const std::size_t len, std::error_code &ec) noexcept override {
            if (!ssl_ || !handshaked_) {
                ec = std::make_error_code(std::errc::not_connected);
                return -1;
            }
            pending_op_ = ssl_operation_type::write;
            const int ret = SSL_write(ssl_, buf, static_cast<int>(len));

            if (ret > 0) {
                ec.clear();
                reset_operation();
                return ret;
            }
            if (const int err = SSL_get_error(ssl_, ret); err == SSL_ERROR_WANT_READ) {
                wants_read_ = true;
                wants_write_ = false;
                wants_retry_ = true;
            } else if (err == SSL_ERROR_WANT_WRITE) {
                wants_read_ = false;
                wants_write_ = true;
                wants_retry_ = true;
            } else {
                wants_retry_ = false;
            }
            ec = openssl_ec(ssl_, ret);
            return -1;
        }

        std::ptrdiff_t read_some(void *buf, const std::size_t len, std::error_code &ec) noexcept override {
            if (!ssl_ || !handshaked_) {
                ec = std::make_error_code(std::errc::not_connected);
                return -1;
            }
            pending_op_ = ssl_operation_type::read;
            const int ret = SSL_read(ssl_, buf, static_cast<int>(len));
            if (ret > 0) {
                ec.clear();
                reset_operation();
                return ret;
            }
            if (ret == 0) {
                ec.clear();
                handshaked_ = false;
                return 0;
            }
            if (const int err = SSL_get_error(ssl_, ret); err == SSL_ERROR_WANT_READ) {
                wants_read_ = true;
                wants_write_ = false;
                wants_retry_ = true;
            } else if (err == SSL_ERROR_WANT_WRITE) {
                wants_read_ = false;
                wants_write_ = true;
                wants_retry_ = true;
            } else if (err == SSL_ERROR_SSL) {
                const unsigned long err_code = ERR_peek_error();
                const int reason = ERR_GET_REASON(err_code);
                if (reason == SSL_R_UNEXPECTED_EOF_WHILE_READING) {
                    ERR_clear_error();
                    ec.clear();
                    handshaked_ = false;
                    return 0; // 当作 EOF
                }
                /*
                 * workaround for openssl posix/macOS
                 * 并不是所有TLS服务器的实现都标准，例如谷歌的服务器，可能是服务器节点的问题，也可能是服务器本身为了优化，不会走标准行为
                 * 但无论如何，此处，我们则进行完整的一次判断，来把SSL_R_DECRYPTION_FAILED_OR_BAD_RECORD_MAC的情况完全区分开来，避免走错
                 * 或是默许错误的通信流程
                 *
                 * 详细帖子：
                 * http://erlang.org/pipermail/erlang-questions/2010-July/052319.html
                 * https://hachyderm.io/@harrysintonen@infosec.exchange/111857045361610169
                 */
                if (reason == SSL_R_DECRYPTION_FAILED_OR_BAD_RECORD_MAC) {
                    // 验证连接是否真的已关闭
                    char tmp = 0;
                    const ssize_t recv_ret = ::recv(socket_fd_, &tmp, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (recv_ret == 0) {
                        // 连接已正常关闭
                        ERR_clear_error();
                        ec.clear();
                        handshaked_ = false;
                        return 0;
                    }
                    if (recv_ret == -1 && (errno == ECONNRESET || errno == EPIPE)) {
                        // 连接被 RST
                        ERR_clear_error();
                        ec.clear();
                        handshaked_ = false;
                        return 0;
                    }
                    wants_retry_ = false;
                }
                wants_retry_ = false;
            } else {
                wants_retry_ = false;
            }
            ec = openssl_ec(ssl_, ret);
            return -1;
        }

        void async_write_some(const void *buf, std::size_t len, io_context::executor_type executor, // NOLINT
                              completion_op *op) noexcept override {
            if (!op || !ssl_ || !handshaked_) {
                if (op) {
                    op->complete(io::implements::op_result{nullptr, 0, ENOTCONN}, false); // NOLINT
                }
                return;
            }
            pending_op_ = ssl_operation_type::write;
            const int ret = SSL_write(ssl_, buf, static_cast<int>(len));
            if (ret > 0) {
                reset_operation();
                op->complete(io::implements::op_result{nullptr, static_cast<std::size_t>(ret), 0}, false); // NOLINT
                return;
            }
            if (const int err = SSL_get_error(ssl_, ret); err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                wants_retry_ = true;
                wants_read_ = (err == SSL_ERROR_WANT_READ);
                wants_write_ = (err == SSL_ERROR_WANT_WRITE);

                auto *data = new async_io_data{buf, len, op};
                auto *wait_op = new ssl_io_wait_op(this, executor, data, ssl_operation_type::write);
                common_ssl_socket_proxy{executor}.associate_handle(wait_op, static_cast<std::uintptr_t>(socket_fd_), nullptr);
                if (!wait_op->io_handle) {
                    delete wait_op;
                    delete data;
                    op->complete(io::implements::op_result{nullptr, 0, EBADF}, false); // NOLINT
                    return;
                }

#if RAINY_USING_MACOS
                {
                    char probe = 0;
                    const ssize_t r = ::recv(socket_fd_, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        // 连接已关闭或出错，直接报错给上层
                        delete wait_op;
                        op->complete(io::implements::op_result{nullptr, 0, ECONNRESET}, false);
                        return;
                    }
                }
                short filter = wants_read_ ? EVFILT_READ : EVFILT_WRITE;
                struct kevent ev;
                EV_SET(&ev, socket_fd_, filter, EV_ADD | EV_ONESHOT, 0, 0, wait_op);
                int kq = static_cast<int>(reinterpret_cast<std::uintptr_t>(wait_op->io_handle));
                if (::kevent(kq, &ev, 1, nullptr, 0, nullptr) != 0) {
                    delete wait_op;
                    delete data;
                    op->complete({nullptr, 0, errno}, false);
                }
#elif RAINY_USING_LINUX
                auto *ring = static_cast<io_uring *>(wait_op->io_handle);
                if (io_uring_sqe *sqe = io_uring_get_sqe(ring); sqe) {
                    const unsigned poll_mask = wants_read_ ? POLLIN : POLLOUT;
                    io_uring_prep_poll_add(sqe, socket_fd_, poll_mask);
                    io_uring_sqe_set_data(sqe, wait_op);
                    io_uring_submit(ring);
                } else {
                    delete wait_op;
                    delete data;
                    op->complete(io::implements::op_result{nullptr, 0, EBUSY}, false); // NOLINT
                }
#endif
            } else {
                op->complete(io::implements::op_result{nullptr, 0, openssl_ec(ssl_, ret).value()}, false); // NOLINT
            }
        }

        void async_read_some(void *buf, const std::size_t len, io_context::executor_type executor, // NOLINT
                             completion_op *op) noexcept override {
            if (!op || !ssl_ || !handshaked_) {
                if (op) {
                    op->complete(io::implements::op_result{nullptr, 0, ENOTCONN}, false); // NOLINT
                }
                return;
            }

            pending_op_ = ssl_operation_type::read;
            const int ret = SSL_read(ssl_, buf, static_cast<int>(len));

            if (ret > 0) {
                reset_operation();
                op->complete(io::implements::op_result{nullptr, static_cast<std::size_t>(ret), 0}, false); // NOLINT
                return;
            }

            if (ret == 0) {
                handshaked_ = false;
                reset_operation();
                op->complete(io::implements::op_result{nullptr, 0, 0}, false); // NOLINT
                return;
            }

            const int err = SSL_get_error(ssl_, ret);
            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                wants_retry_ = true;
                wants_read_ = (err == SSL_ERROR_WANT_READ);
                wants_write_ = (err == SSL_ERROR_WANT_WRITE);

                auto *data = new async_io_data{buf, len, op};
                auto *wait_op = new ssl_io_wait_op(this, executor, data, ssl_operation_type::read);
                common_ssl_socket_proxy{executor}.associate_handle(wait_op, static_cast<std::uintptr_t>(socket_fd_), nullptr);
                if (!wait_op->io_handle) {
                    delete wait_op;
                    delete data;
                    op->complete(io::implements::op_result{nullptr, 0, EBADF}, false); // NOLINT
                    return;
                }

#if RAINY_USING_MACOS
                {
                    char probe = 0;
                    const ssize_t r = ::recv(socket_fd_, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        // 连接已关闭或出错，直接报错给上层
                        delete wait_op;
                        op->complete(io::implements::op_result{nullptr, 0, ECONNRESET}, false);
                        return;
                    }
                }
                short filter = wants_read_ ? EVFILT_READ : EVFILT_WRITE;
                struct kevent ev;
                EV_SET(&ev, socket_fd_, filter, EV_ADD | EV_ONESHOT, 0, 0, wait_op);
                int kq = static_cast<int>(reinterpret_cast<std::uintptr_t>(wait_op->io_handle));
                if (::kevent(kq, &ev, 1, nullptr, 0, nullptr) != 0) {
                    delete wait_op;
                    delete data;
                    op->complete({nullptr, 0, errno}, false);
                }
#elif RAINY_USING_LINUX
                auto *ring = static_cast<io_uring *>(wait_op->io_handle);
                if (io_uring_sqe *sqe = io_uring_get_sqe(ring)) {
                    const unsigned poll_mask = wants_read_ ? POLLIN : POLLOUT;
                    io_uring_prep_poll_add(sqe, socket_fd_, poll_mask);
                    io_uring_sqe_set_data(sqe, wait_op);
                    io_uring_submit(ring);
                } else {
                    delete wait_op;
                    delete data;
                    op->complete(io::implements::op_result{nullptr, 0, EBUSY}, false); // NOLINT
                }
#endif
                return;
            }

            if (err == SSL_ERROR_SSL) {
                const unsigned long err_code = ERR_peek_error();
                const int reason = ERR_GET_REASON(err_code);

                if (reason == SSL_R_UNEXPECTED_EOF_WHILE_READING) {
                    ERR_clear_error();
                    handshaked_ = false;
                    op->complete(io::implements::op_result{nullptr, 0, 0}, false); // NOLINT
                    return;
                }
                /*
                 * workaround for openssl linux/macOS
                 * 并不是所有TLS服务器的实现都标准，例如谷歌的服务器，可能是服务器节点的问题，也可能是服务器本身为了优化，不会走标准行为
                 * 但无论如何，此处，我们则进行完整的一次判断，来把SSL_R_DECRYPTION_FAILED_OR_BAD_RECORD_MAC的情况完全区分开来，避免走错
                 * 或是默许错误的通信流程
                 *
                 * 详细帖子：
                 * http://erlang.org/pipermail/erlang-questions/2010-July/052319.html
                 * https://hachyderm.io/@harrysintonen@infosec.exchange/111857045361610169
                 */
                if (reason == SSL_R_DECRYPTION_FAILED_OR_BAD_RECORD_MAC) {
                    char tmp = 0;
                    const ssize_t recv_ret = ::recv(socket_fd_, &tmp, 1, MSG_PEEK | MSG_DONTWAIT);
                    if (recv_ret == 0) {
                        ERR_clear_error();
                        handshaked_ = false;
                        op->complete(io::implements::op_result{nullptr, 0, 0}, false); // NOLINT
                        return;
                    }
                    if (recv_ret == -1 && (errno == ECONNRESET || errno == EPIPE)) {
                        ERR_clear_error();
                        handshaked_ = false;
                        op->complete(io::implements::op_result{nullptr, 0, 0}, false); // NOLINT
                        return;
                    }
                }
            }

            op->complete(io::implements::op_result{nullptr, 0, openssl_ec(ssl_, ret).value()}, false); // NOLINT
        }

        RAINY_NODISCARD bool is_handshaked() const noexcept override {
            return handshaked_;
        }

        RAINY_NODISCARD bool is_open() const noexcept override {
            return ssl_ != nullptr && socket_fd_ != invalid_socket_value;
        }

        RAINY_NODISCARD text::string negotiated_protocol() const noexcept override { // NOLINT
            if (!ssl_) {
                return {};
            }
            const unsigned char *proto = nullptr;
            unsigned int proto_len = 0;
            SSL_get0_alpn_selected(ssl_, &proto, &proto_len);
            if (proto && proto_len > 0) {
                return {reinterpret_cast<const char *>(proto), proto_len};
            }
            return {};
        }

        RAINY_NODISCARD text::string peer_certificate_subject() const noexcept override {
            return get_cert_field(true);
        }

        RAINY_NODISCARD text::string peer_certificate_issuer() const noexcept override {
            return get_cert_field(false);
        }

        void set_server_name(const char *hostname) noexcept override { // NOLINT
            server_name_ = hostname ? hostname : "";
            if (ssl_ && !server_name_.empty() && !is_server_) {
                SSL_set_tlsext_host_name(ssl_, server_name_.c_str());
            }
        }

        RAINY_NODISCARD const char *server_name() const noexcept override {
            return server_name_.c_str();
        }

        void *native_handle() noexcept override {
            return ssl_;
        }

        RAINY_NODISCARD ssl_operation_type pending_operation() const noexcept override {
            return pending_op_;
        }

        RAINY_NODISCARD bool wants_retry() const noexcept override {
            return wants_retry_;
        }

        RAINY_NODISCARD bool wants_read() const noexcept override {
            return wants_read_;
        }

        RAINY_NODISCARD bool wants_write() const noexcept override {
            return wants_write_;
        }

        void reset_operation() noexcept override {
            pending_op_ = ssl_operation_type::read;
            wants_retry_ = false;
            wants_read_ = false;
            wants_write_ = false;
        }

    private:
        void destroy_session() noexcept {
            if (ssl_) {
                SSL_shutdown(ssl_);
                SSL_free(ssl_);
                ssl_ = nullptr;
            }
            owned_ctx_.reset();
            handshaked_ = false;
            reset_operation();
        }

        struct async_io_data {
            const void *buf;
            std::size_t len;
            completion_op *user_op;

            async_io_data(const void *b, const std::size_t l, completion_op *op) : buf(b), len(l), user_op(op) {
            }

            async_io_data(void *b, const std::size_t l, completion_op *op) : buf(b), len(l), user_op(op) {
            }
        };

        class ssl_wait_op : public io::implements::completion_op {
        public:
            ssl_wait_op(ssl_stream_impl *stream, io_context::executor_type exec, completion_op *user, const ssl_operation_type type) :
                completion_op(&do_complete), stream_(stream), executor_(utility::move(exec)), user_op_(user), op_type_(type) {
            }

            static void do_complete(completion_op *self, const io::implements::op_result &,
                                    const bool cancelled) noexcept {
                auto *me = static_cast<ssl_wait_op *>(self);
                if (cancelled) {
                    me->user_op_->complete(io::implements::op_result{nullptr, 0, ECANCELED}, true);
                    delete me;
                    return;
                }

                switch (me->op_type_) {
                    case ssl_operation_type::handshake:
                        me->stream_->async_handshake(me->executor_, me->user_op_);
                        break;
                    case ssl_operation_type::shutdown:
                        me->stream_->async_shutdown(me->executor_, me->user_op_);
                        break;
                    default:
                        me->user_op_->complete(io::implements::op_result{nullptr, 0, EINVAL}, false);
                        break;
                }
                delete me;
            }

        private:
            ssl_stream_impl *stream_;
            io_context::executor_type executor_;
            completion_op *user_op_;
            ssl_operation_type op_type_;
        };

        class ssl_io_wait_op : public io::implements::completion_op {
        public:
            ssl_io_wait_op(ssl_stream_impl *stream, io_context::executor_type exec, async_io_data *data,
                           const ssl_operation_type type) :
                completion_op(&do_complete), stream_(stream), executor_(utility::move(exec)), data_(data), op_type_(type) {
            }

            static void do_complete(completion_op *self, const io::implements::op_result &, const bool cancelled) noexcept {
                const auto *me = static_cast<ssl_io_wait_op *>(self);
                if (cancelled) {
                    me->user_op()->complete(io::implements::op_result{nullptr, 0, ECANCELED}, true);
                    delete me->data_;
                    delete me;
                    return;
                }

                // 同样在重试前开启新的 work
                if (me->op_type_ == ssl_operation_type::write) {
                    me->stream_->async_write_some(me->data_->buf, me->data_->len, me->executor_, me->user_op());
                } else if (me->op_type_ == ssl_operation_type::read) {
                    me->stream_->async_read_some(const_cast<void *>(me->data_->buf), me->data_->len, me->executor_, me->user_op());
                } else {
                    me->executor_.on_work_finished(); // 未知操作，回滚
                }

                delete me->data_;
                delete me;
            }

        private:
            RAINY_NODISCARD completion_op *user_op() const {
                return data_->user_op;
            }

            ssl_stream_impl *stream_;
            io_context::executor_type executor_;
            async_io_data *data_;
            ssl_operation_type op_type_;
        };

        std::error_code apply_context_internal(ssl_context_impl *ctx) noexcept { // NOLINT
            if (!ctx || !ssl_) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            int mode = SSL_VERIFY_NONE;
            if (const auto vm = ctx->verify_mode(); static_cast<int>(vm) & static_cast<int>(ssl::verify_mode::peer)) {
                mode = SSL_VERIFY_PEER;
                if (static_cast<int>(vm) & static_cast<int>(ssl::verify_mode::fail_if_no_peer_cert)) {
                    mode |= SSL_VERIFY_FAIL_IF_NO_PEER_CERT;
                }
            }
            SSL_set_verify(ssl_, mode, nullptr);
            SSL_set_verify_depth(ssl_, ctx->verify_depth());

            if (!is_server_) {
                if (const auto error = ctx->apply_client_alpn(ssl_)) {
                    return error;
                }
            }

            if (!is_server_ && !server_name_.empty()) {
                SSL_set_tlsext_host_name(ssl_, server_name_.c_str());
            }
            return {};
        }

        RAINY_NODISCARD text::string get_cert_field(const bool subject) const noexcept { // NOLINT
            if (!ssl_) {
                return {};
            }
            X509 *cert = SSL_get_peer_certificate(ssl_);
            if (!cert) {
                return {};
            }
            char buf[512];
            const X509_NAME *name = subject ? X509_get_subject_name(cert) : X509_get_issuer_name(cert);
            X509_NAME_oneline(name, buf, sizeof(buf));
            X509_free(cert);
            return {buf};
        }

        SSL *ssl_{nullptr};
        core::memory::nebula_ptr<SSL_CTX, ssl_context_deleter> owned_ctx_;
        native_socket_t socket_fd_{invalid_socket_value};
        ssl_context_impl *pending_ctx_{nullptr};
        bool is_server_{false};
        bool handshaked_{false};
        text::string server_name_;

        ssl_operation_type pending_op_{ssl_operation_type::read};
        bool wants_retry_{false};
        bool wants_read_{false};
        bool wants_write_{false};
    };

    core::memory::nebula_ptr<ssl_context_impl_base> create_ssl_context_impl() {
        return core::memory::make_nebula<ssl_context_impl>();
    }

    core::memory::nebula_ptr<ssl_stream_impl_base> create_ssl_stream_impl() {
        return core::memory::make_nebula<ssl_stream_impl>();
    }
}

#else

namespace rainy::foundation::io::net::implements {
    class openssl_not_implement_error : public core::exceptions::logic::logic_error {
    public:
        openssl_not_implement_error(const core::diagnostics::source_location &location) :
            logic_error("You see this exception it means that you cannot use tls crypto function without build with a tls backend.\n"
                        "If you don't have OpenSSL, you can follow these instructions:\n\n"
                        "Option 1: Install OpenSSL via system package manage (Unix-Like Platform)r:\n"
                        "  - Ubuntu/Debian/Mint: sudo apt install libssl-dev\n"
                        "  - Fedora/RHEL/CentOS: sudo dnf install openssl-devel\n"
                        "  - ArchLinux/Manjaro: sudo pacman -S openssl\n"
                        "  - Alpine Linux: sudo apk add openssl-dev\n"
                        "  - macOS (Homebrew): brew install openssl\n"
                        "  - macOS (MacPorts): sudo port install openssl\n\n"
                        "Option 2: Install OpenSSL via vcpkg (cross-platform):\n"
                        "  - Install vcpkg: git clone https://github.com/Microsoft/vcpkg.git\n"
                        "  - Bootstrap vcpkg: ./vcpkg/bootstrap-vcpkg.sh (Linux/macOS) or .\\vcpkg\\bootstrap-vcpkg.bat (Windows)\n"
                        "  - Install OpenSSL: ./vcpkg/vcpkg install openssl\n"
                        "  - Integrate with your build system: ./vcpkg/vcpkg integrate install\n\n"
                        "For more information, visit:\n"
                        "  - OpenSSL: https://www.openssl.org/\n"
                        "  - vcpkg: https://github.com/microsoft/vcpkg\n",
                        location) {
        }
    };

    static void throw_openssl_not_implement_error(
        const core::diagnostics::source_location &location = core::diagnostics::source_location::current()) {
        core::exceptions::throw_exception(openssl_not_implement_error{location});
    }
}

namespace rainy::foundation::io::net::implements {
    core::memory::nebula_ptr<ssl_context_impl_base> create_ssl_context_impl() {
        throw_openssl_not_implement_error();
        return {};
    }

    core::memory::nebula_ptr<ssl_stream_impl_base> create_ssl_stream_impl() {
        throw_openssl_not_implement_error();
        return {};
    }
}

#endif
