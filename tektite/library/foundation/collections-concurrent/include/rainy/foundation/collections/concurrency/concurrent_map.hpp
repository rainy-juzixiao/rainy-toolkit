#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP

#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/foundation/collections/unordered_map.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>

namespace rainy::foundation::collections::concurrency {
    /**
     * @brief 按键分段加锁的并发映射。
     * @tparam Key 键类型
     * @tparam Mapped 值类型
     * @tparam Hash 哈希函数
     * @attention 查询通过输出参数复制值；容器不向锁外暴露元素引用。析构时不得有并发访问。
     */
    template <typename Key, typename Mapped, typename Hash = utility::hash<Key>>
    class concurrent_map {
    public:
        using key_type = Key;
        using mapped_type = Mapped;
        using size_type = decltype(sizeof(0));

        concurrent_map() = default;
        concurrent_map(const concurrent_map &) = delete;
        concurrent_map &operator=(const concurrent_map &) = delete;

        /**
         * @brief 插入不存在的键。
         * @param key 键
         * @param args 值构造参数
         * @return 插入成功时返回 true
         */
        template <typename... Args>
        bool try_emplace(const key_type &key, Args &&...args) {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            if (part.values.contains(key)) {
                return false;
            }
            part.values.emplace(key, mapped_type(utility::forward<Args>(args)...));
            size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            return true;
        }

        /**
         * @brief 插入或替换键对应的值。
         * @param key 键
         * @param value 新值
         * @return 插入新键时返回 true
         */
        template <typename Value>
        bool insert_or_assign(const key_type &key, Value &&value) {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            const bool inserted = part.values.insert_or_assign(key, utility::forward<Value>(value)).second;
            if (inserted) {
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            }
            return inserted;
        }

        /**
         * @brief 将指定键的值复制到输出参数。
         * @param key 键
         * @param output 接收值的对象
         * @return 找到键时返回 true
         */
        bool find_copy(const key_type &key, mapped_type &output) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                return false;
            }
            output = it->second;
            return true;
        }

        /**
         * @brief 检查键是否存在。
         * @param key 键
         */
        bool contains(const key_type &key) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            return part.values.contains(key);
        }

        /**
         * @brief 删除键。
         * @param key 键
         * @return 删除成功时返回 true
         */
        bool erase(const key_type &key) {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            if (part.values.erase(key) == 0) {
                return false;
            }
            size_.fetch_sub(1, core::concurrency::memory_order_relaxed);
            return true;
        }

        /**
         * @brief 返回当前元素数。
         */
        size_type size() const noexcept {
            return size_.load(core::concurrency::memory_order_acquire);
        }

        /**
         * @brief 检查映射是否为空。
         */
        bool empty() const noexcept {
            return size() == 0;
        }

    private:
        static constexpr size_type stripe_count = 64;
        struct stripe {
            mutable foundation::concurrency::mutex mutex;
            foundation::collections::unordered_map<key_type, mapped_type> values;
        };

        stripe &stripe_for(const key_type &key) const {
            return stripes_[hasher_(key) % stripe_count];
        }

        mutable stripe stripes_[stripe_count];
        Hash hasher_{};
        core::concurrency::atomic<size_type> size_{0};
    };
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::concurrent_map;
}

#endif
