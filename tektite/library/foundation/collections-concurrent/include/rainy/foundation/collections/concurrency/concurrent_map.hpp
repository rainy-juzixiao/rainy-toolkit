#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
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
        using value_type = core::container::pair<const key_type, mapped_type>;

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
         * @brief 插入一个键值对。
         * @param value 键值对
         * @return 插入成功时返回 true
         */
        bool insert(const value_type &value) {
            return try_emplace(value.first, value.second);
        }

        /**
         * @brief 插入迭代器区间中的键值对。
         * @param first 起始迭代器
         * @param last 结束迭代器
         */
        template <typename Iter>
        void insert(Iter first, Iter last) {
            for (; first != last; ++first) {
                insert(*first);
            }
        }

        /**
         * @brief 插入范围中的键值对。
         * @param range 输入范围
         */
        template <typename Range>
        void insert_range(Range &&range) {
            for (auto &&value: range) {
                insert(value);
            }
        }

        /**
         * @brief 插入一个键值对。
         * @param key 键
         * @param value 值
         * @return 插入成功时返回 true
         */
        template <typename Value>
        bool emplace(const key_type &key, Value &&value) {
            return try_emplace(key, utility::forward<Value>(value));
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
         * @brief 将指定键的值复制到输出参数。
         * @param key 键
         * @param output 接收值的对象
         * @return 找到键时返回 true
         */
        bool find(const key_type &key, mapped_type &output) const {
            return find_copy(key, output);
        }

        /**
         * @brief 获取指定键的值副本。
         * @param key 键
         * @return 值副本
         */
        mapped_type at(const key_type &key) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                core::exceptions::logic::throw_out_of_range("concurrent_map::at: key not found");
            }
            return it->second;
        }

        /**
         * @brief 在锁保护下访问指定键的值。
         * @param key 键
         * @param fn 接收值引用的函数
         * @return 键存在时返回 true
         */
        template <typename Fn>
        bool with_value(const key_type &key, Fn &&fn) {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                return false;
            }
            utility::forward<Fn>(fn)(it->second);
            return true;
        }

        /**
         * @brief 在锁保护下只读访问指定键的值。
         * @param key 键
         * @param fn 接收常量值引用的函数
         * @return 键存在时返回 true
         */
        template <typename Fn>
        bool with_value(const key_type &key, Fn &&fn) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                return false;
            }
            utility::forward<Fn>(fn)(static_cast<const mapped_type &>(it->second));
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
         * @brief 返回键的出现次数。
         * @param key 键
         * @return 键存在时为一，否则为零
         */
        size_type count(const key_type &key) const {
            return contains(key) ? 1 : 0;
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
         * @brief 删除所有元素。与其他并发操作逐段同步。
         */
        void clear() {
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                const size_type removed = part.values.size();
                part.values.clear();
                size_.fetch_sub(removed, core::concurrency::memory_order_relaxed);
            }
        }

        /**
         * @brief 删除满足谓词的元素。
         * @param pred 接收键值对的谓词
         * @return 删除的元素数
         */
        template <typename Pred>
        size_type erase_if(Pred &&pred) {
            size_type removed = 0;
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                for (auto it = part.values.begin(); it != part.values.end();) {
                    if (pred(*it)) {
                        it = part.values.erase(it);
                        ++removed;
                        size_.fetch_sub(1, core::concurrency::memory_order_relaxed);
                    } else {
                        ++it;
                    }
                }
            }
            return removed;
        }

        /**
         * @brief 复制各分段的键值对以供遍历。
         * @return 键值对副本集合
         * @attention 各分段依次复制，存在并发修改时并非全局同一时刻的快照。
         */
        auto snapshot() const -> core::collections::vector<value_type> {
            core::collections::vector<value_type> result;
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                for (const auto &value: part.values) {
                    result.push_back(value);
                }
            }
            return result;
        }

        /**
         * @brief 返回当前元素数。
         */
        size_type size() const noexcept {
            return size_.load(core::concurrency::memory_order_acquire);
        }

        /**
         * @brief 返回容器可表示的最大元素数。
         */
        static constexpr size_type max_size() noexcept {
            return static_cast<size_type>(-1);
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
