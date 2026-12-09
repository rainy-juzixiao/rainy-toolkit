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
