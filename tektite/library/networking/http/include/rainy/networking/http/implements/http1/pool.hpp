#ifndef RAINY_NETWORKING_HTTP_HTTP1_POOL_HPP
#define RAINY_NETWORKING_HTTP_HTTP1_POOL_HPP

#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>

namespace rainy::networking::http::http1 {
    struct origin {
        core::text::string host;
        std::uint16_t port;
        bool tls;
    };

    class connection_pool {
    public:
        ~connection_pool();

        class reservation {
        public:
            reservation(connection_pool &pool, const origin &key, implements::deadline limit, std::error_code &error);
            ~reservation();
            reservation(const reservation &) = delete;
            reservation &operator=(const reservation &) = delete;

        private:
            connection_pool &pool_;
            const origin &key_;
            bool held_{false};
        };

        core::memory::nebula_ptr<connection> take(const origin &key);
        void put(const origin &key, core::memory::nebula_ptr<connection> stream);
        void clear() noexcept;

    private:
        struct entry {
            origin key;
            implements::deadline expires;
            core::memory::nebula_ptr<connection> stream;
        };

        struct active_origin {
            origin key;
            std::size_t count;
        };

        bool acquire(const origin &key, implements::deadline limit);
        void release(const origin &key) noexcept;
        void prune(implements::deadline now);
        void reap();

        foundation::concurrency::mutex mutex_;
        foundation::concurrency::condition_variable changed_;
        foundation::concurrency::condition_variable available_;
        core::collections::vector<entry> idle_;
        core::collections::vector<active_origin> active_;
        bool stopping_{false};
        foundation::concurrency::thread reaper_;
    };
}
#endif
