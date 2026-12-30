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
#include <rainy/networking/http/implements/http1/pool.hpp>
#include <rainy/networking/http/implements/reactor.hpp>

namespace rainy::networking::http::http1 {
    namespace {
        constexpr std::size_t max_connections_per_origin = 8;
        constexpr std::size_t max_idle_per_origin = 4;
        constexpr std::size_t max_idle_connections = 32;
        constexpr auto idle_timeout = std::chrono::seconds(60);

        bool same_origin(const origin &left, const origin &right) {
            return left.port == right.port && left.tls == right.tls && left.host == right.host;
        }
    }

    connection_pool::~connection_pool() {
        if (reaper_.joinable()) {
            {
                foundation::concurrency::unique_lock lock(mutex_);
                stopping_ = true;
            }
            changed_.notify_one();
            reaper_.join();
        }
    }

    connection_pool::reservation::reservation(connection_pool &pool, const origin &key, const implements::deadline limit,
                                              std::error_code &error) : pool_(pool), key_(key), held_(pool_.acquire(key_, limit)) {
        if (!held_) {
            error = std::make_error_code(std::errc::timed_out);
        }
    }

    connection_pool::reservation::~reservation() {
        if (held_) {
            pool_.release(key_);
        }
    }

    bool connection_pool::acquire(const origin &key, const implements::deadline limit) {
        foundation::concurrency::unique_lock lock(mutex_);
        for (;;) {
            if (std::chrono::steady_clock::now() >= limit) {
                return false;
            }
            auto position = active_.begin();
            for (; position != active_.end(); ++position) {
                if (same_origin(position->key, key)) {
                    break;
                }
            }
            if (position == active_.end()) {
                active_.push_back({key, 1}); // NOLINT
                return true;
            }
            if (position->count < (implements::reactor::active() ? 64u : max_connections_per_origin)) {
                ++position->count;
                return true;
            }
            if (implements::reactor::active()) {
                lock.unlock();
                implements::reactor::suspend();
                lock.lock();
            } else if (limit == (implements::deadline::max)()) {
                available_.wait(lock);
            } else {
                available_.wait_until(lock, limit);
            }
        }
    }

    void connection_pool::release(const origin &key) noexcept {
        {
            foundation::concurrency::unique_lock lock(mutex_);
            for (auto position = active_.begin(); position != active_.end(); ++position) {
                if (same_origin(position->key, key)) {
                    if (--position->count == 0) {
                        active_.erase(position);
                    }
                    break;
                }
            }
        }
        available_.notify_all();
    }

    void connection_pool::reap() {
        foundation::concurrency::unique_lock lock(mutex_);
        while (!stopping_) {
            prune(std::chrono::steady_clock::now());
            if (idle_.empty()) {
                changed_.wait(lock);
            } else {
                changed_.wait_until(lock, idle_.front().expires);
            }
        }
    }

    void connection_pool::prune(const implements::deadline now) {
        auto it = idle_.begin();
        while (it != idle_.end()) {
            if (it->expires <= now) {
                it = idle_.erase(it);
            } else {
                ++it;
            }
        }
    }

    core::memory::nebula_ptr<connection> connection_pool::take(const origin &key) {
        foundation::concurrency::unique_lock lock(mutex_);
        prune(std::chrono::steady_clock::now());
        for (auto i = idle_.size(); i > 0; --i) {
            if (const auto it = idle_.begin() + (i - 1); same_origin(it->key, key)) {
                auto stream = utility::move(it->stream);
                idle_.erase(it);
                if (stream->reusable()) {
                    return stream;
                }
            }
        }
        return {};
    }

    void connection_pool::put(const origin &key, core::memory::nebula_ptr<connection> stream) {
        foundation::concurrency::unique_lock lock(mutex_);
        const auto now = std::chrono::steady_clock::now();
        prune(now);
        std::size_t count = 0;
        for (const auto &entry: idle_) {
            if (same_origin(entry.key, key)) {
                ++count;
            }
        }
        if (count < max_idle_per_origin) {
            if (!reaper_.joinable()) {
                try {
                    reaper_.start([this] { reap(); });
                } catch (const std::system_error &) {
                    return;
                }
            }
            if (idle_.size() >= max_idle_connections) {
                idle_.erase(idle_.begin());
            }
            idle_.push_back({key, now + idle_timeout, utility::move(stream)}); // NOLINT
            changed_.notify_one();
        }
    }

    void connection_pool::clear() noexcept {
        foundation::concurrency::unique_lock lock(mutex_);
        idle_.clear();
        changed_.notify_one();
    }
}
