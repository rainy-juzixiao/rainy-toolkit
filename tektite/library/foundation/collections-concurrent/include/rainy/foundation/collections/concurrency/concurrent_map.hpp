#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/foundation/collections/concurrency/implements/hazard_snapshot.hpp>
#include <rainy/foundation/collections/map.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/concurrency/shared_mutex.hpp>

namespace rainy::foundation::collections::implements {
    /**
     * @brief 使用红黑树和读写锁的有序并发映射。
     * @tparam Multi 是否允许重复键
     * @tparam Key 键类型
     * @tparam Mapped 映射值类型
     * @tparam Compare 键比较器
     * @tparam Allocator 分配器
     * @attention 迭代器只在对应持锁视图内有效，析构时不得有并发访问。
     */
    template <bool Multi, typename Key, typename Mapped, typename Compare = functional::less<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class basic_concurrent_ordered_map {
    public:
        using key_type = Key;
        using mapped_type = Mapped;
        using value_type = core::container::pair<const Key, Mapped>;
        using key_compare = Compare;
        using allocator_type = Allocator;
        using map_type =
            type_traits::other_trans::conditional_t<Multi, foundation::collections::multimap<Key, Mapped, Compare, Allocator>,
                                                    foundation::collections::map<Key, Mapped, Compare, Allocator>>;
        using size_type = typename map_type::size_type;
        using node_type = typename map_type::node_type;
        using snapshot_type = core::collections::vector<value_type>;
        using protected_snapshot_guard = typename hazard_snapshot_cache<snapshot_type>::guard;

        /**
         * @brief 持有共享锁的有序只读视图。
         */
        class read_guard {
        public:
            explicit read_guard(const basic_concurrent_ordered_map &owner) : lock_(owner.mutex_), values_(owner.values_) {
            }

            auto begin() const {
                return values_.begin();
            }

            auto end() const {
                return values_.end();
            }

            const map_type *operator->() const noexcept {
                return &values_;
            }

            const map_type &operator*() const noexcept {
                return values_;
            }

        private:
            foundation::concurrency::shared_lock<foundation::concurrency::shared_mutex> lock_;
            const map_type &values_;
        };

        /**
         * @brief 持有独占锁的有序可写视图。
         */
        class write_guard {
        public:
            explicit write_guard(basic_concurrent_ordered_map &owner) : lock_(owner.mutex_), values_(owner.values_) {
            }

            auto begin() {
                return values_.begin();
            }

            auto end() {
                return values_.end();
            }

            map_type *operator->() noexcept {
                return &values_;
            }

            map_type &operator*() noexcept {
                return values_;
            }

        private:
            foundation::concurrency::unique_lock<foundation::concurrency::shared_mutex> lock_;
            map_type &values_;
        };

        basic_concurrent_ordered_map() = default;

        explicit basic_concurrent_ordered_map(const key_compare &compare, const allocator_type &allocator = allocator_type()) :
            values_(compare, allocator) {
        }

        template <typename Iter>
        basic_concurrent_ordered_map(Iter first, Iter last, const key_compare &compare = key_compare(),
                                     const allocator_type &allocator = allocator_type()) : values_(first, last, compare, allocator) {
        }

        basic_concurrent_ordered_map(const basic_concurrent_ordered_map &) = delete;
        basic_concurrent_ordered_map &operator=(const basic_concurrent_ordered_map &) = delete;

        /**
         * @brief 获取持锁的有序只读视图。
         */
        read_guard read() const {
            return read_guard(*this);
        }

        /**
         * @brief 获取持锁的有序可写视图。
         */
        write_guard write() {
            return write_guard(*this);
        }

        /**
         * @brief 插入不存在的键。
         */
        template <typename... Args>
        bool try_emplace(const key_type &key, Args &&...args)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.try_emplace(key, utility::forward<Args>(args)...).second;
        }

        /**
         * @brief 插入键值对。
         */
        bool insert(const value_type &value) {
            foundation::concurrency::unique_lock lock(mutex_);
            if constexpr (Multi) {
                values_.insert(value);
                return true;
            } else {
                return values_.insert(value).second;
            }
        }

        /**
         * @brief 插入键值对。
         */
        bool insert(value_type &&value) {
            foundation::concurrency::unique_lock lock(mutex_);
            if constexpr (Multi) {
                values_.insert(utility::move(value));
                return true;
            } else {
                return values_.insert(utility::move(value)).second;
            }
        }

        /**
         * @brief 插入从有序映射提取的节点。
         */
        bool insert(node_type &node) {
            if (node.empty()) {
                return false;
            }
            foundation::concurrency::unique_lock lock(mutex_);
            if constexpr (Multi) {
                values_.insert(utility::move(node));
                return true;
            } else {
                auto result = values_.insert(utility::move(node));
                if (result.inserted) {
                    return true;
                }
                node = utility::move(result.node);
                return false;
            }
        }

        /**
         * @brief 插入迭代器区间。
         */
        template <typename Iter>
        void insert(Iter first, Iter last) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.insert(first, last);
        }

        /**
         * @brief 插入范围中的键值对。
         */
        template <typename Range>
        void insert_range(Range &&range) {
            foundation::concurrency::unique_lock lock(mutex_);
            for (auto &&value: range) {
                values_.insert(value);
            }
        }

        /**
         * @brief 插入键和值。
         */
        template <typename Value>
        bool emplace(const key_type &key, Value &&value) {
            foundation::concurrency::unique_lock lock(mutex_);
            if constexpr (Multi) {
                values_.emplace(key, utility::forward<Value>(value));
                return true;
            } else {
                return values_.emplace(key, utility::forward<Value>(value)).second;
            }
        }

        /**
         * @brief 插入新键或替换现有值。
         */
        template <typename Value>
        bool insert_or_assign(const key_type &key, Value &&value)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.insert_or_assign(key, utility::forward<Value>(value)).second;
        }

        /**
         * @brief 只在键不存在时插入值。
         */
        bool put_if_absent(const key_type &key, const mapped_type &value)
            requires(!Multi)
        {
            return try_emplace(key, value);
        }

        /**
         * @brief 只在键对应预期值时删除。
         */
        bool erase_if_equal(const key_type &key, const mapped_type &expected)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end() || !(it->second == expected)) {
                return false;
            }
            values_.erase(it);
            return true;
        }

        /**
         * @brief 只在键对应预期值时替换。
         */
        bool replace_if_equal(const key_type &key, const mapped_type &expected, const mapped_type &replacement)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end() || !(it->second == expected)) {
                return false;
            }
            it->second = replacement;
            return true;
        }

        /**
         * @brief 只在键存在时替换其值。
         */
        bool replace(const key_type &key, const mapped_type &replacement)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                return false;
            }
            it->second = replacement;
            return true;
        }

        /**
         * @brief 在键不存在时计算并插入值。
         * @attention 回调期间持有独占锁，不得重入该映射。
         */
        template <typename Fn>
        mapped_type compute_if_absent(const key_type &key, Fn &&fn)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it != values_.end()) {
                return it->second;
            }
            mapped_type value = utility::forward<Fn>(fn)(key);
            values_.emplace(key, value);
            return value;
        }

        /**
         * @brief 在键存在时计算并保存新值。
         * @attention 回调期间持有独占锁，不得重入该映射。
         */
        template <typename Fn>
        bool compute_if_present(const key_type &key, Fn &&fn)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                return false;
            }
            mapped_type replacement = utility::forward<Fn>(fn)(static_cast<const mapped_type &>(it->second));
            it->second = utility::move(replacement);
            return true;
        }

        /**
         * @brief 根据键与原值计算并保存新值。
         * @attention 回调期间持有独占锁，不得重入该映射。
         */
        template <typename Fn>
        mapped_type compute(const key_type &key, Fn &&fn)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            const mapped_type *current = it == values_.end() ? nullptr : &it->second;
            mapped_type replacement = utility::forward<Fn>(fn)(key, current);
            if (current) {
                it->second = replacement;
            } else {
                values_.emplace(key, replacement);
            }
            return replacement;
        }

        /**
         * @brief 按键原子归并一个值。
         * @attention 回调期间持有独占锁，不得重入该映射。
         */
        template <typename Fn>
        mapped_type merge_value(const key_type &key, const mapped_type &value, Fn &&fn)
            requires(!Multi)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                values_.emplace(key, value);
                return value;
            }
            mapped_type replacement = utility::forward<Fn>(fn)(it->second, value);
            it->second = replacement;
            return replacement;
        }

        /**
         * @brief 将指定键的值复制到输出参数。
         */
        bool find_copy(const key_type &key, mapped_type &output) const {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                return false;
            }
            output = it->second;
            return true;
        }

        /**
         * @brief 将指定键的值复制到输出参数。
         */
        bool find(const key_type &key, mapped_type &output) const {
            return find_copy(key, output);
        }

        /**
         * @brief 返回指定键的值或默认值副本。
         */
        mapped_type get_or_default(const key_type &key, const mapped_type &fallback) const {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.find(key);
            return it == values_.end() ? fallback : it->second;
        }

        /**
         * @brief 返回指定键的值副本。
         */
        mapped_type at(const key_type &key) const
            requires(!Multi)
        {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                core::exceptions::logic::throw_out_of_range("concurrent_map::at: key not found");
            }
            return it->second;
        }

        /**
         * @brief 在独占锁中访问指定键的值。
         */
        template <typename Fn>
        bool with_value(const key_type &key, Fn &&fn) {
            foundation::concurrency::unique_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                return false;
            }
            utility::forward<Fn>(fn)(it->second);
            return true;
        }

        /**
         * @brief 在共享锁中只读访问指定键的值。
         */
        template <typename Fn>
        bool with_value(const key_type &key, Fn &&fn) const {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                return false;
            }
            utility::forward<Fn>(fn)(static_cast<const mapped_type &>(it->second));
            return true;
        }

        /**
         * @brief 检查指定键是否存在。
         */
        bool contains(const key_type &key) const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.contains(key);
        }

        /**
         * @brief 返回指定键的出现次数。
         */
        size_type count(const key_type &key) const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.count(key);
        }

        /**
         * @brief 复制指定键对应的所有值。
         */
        core::collections::vector<mapped_type> equal_range_copy(const key_type &key) const {
            foundation::concurrency::shared_lock lock(mutex_);
            core::collections::vector<mapped_type> result;
            auto range = values_.equal_range(key);
            for (auto it = range.first; it != range.second; ++it) {
                result.push_back(it->second);
            }
            return result;
        }

        /**
         * @brief 复制第一个不小于指定键的元素。
         */
        bool lower_bound_copy(const key_type &key, key_type &found_key, mapped_type &output) const {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.lower_bound(key);
            if (it == values_.end()) {
                return false;
            }
            found_key = it->first;
            output = it->second;
            return true;
        }

        /**
         * @brief 复制第一个大于指定键的元素。
         */
        bool upper_bound_copy(const key_type &key, key_type &found_key, mapped_type &output) const {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.upper_bound(key);
            if (it == values_.end()) {
                return false;
            }
            found_key = it->first;
            output = it->second;
            return true;
        }

        /**
         * @brief 删除指定键的所有元素。
         */
        size_type erase(const key_type &key) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.erase(key);
        }

        /**
         * @brief 提取指定键的一个节点。
         */
        node_type extract(const key_type &key) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.extract(key);
        }

        /**
         * @brief 从另一映射转移可插入的节点。
         */
        void merge(basic_concurrent_ordered_map &other) {
            if (this == &other) {
                return;
            }
            foundation::concurrency::unique_lock transfer_lock(transfer_mutex_);
            foundation::concurrency::unique_lock left_lock(mutex_);
            foundation::concurrency::unique_lock right_lock(other.mutex_);
            values_.merge(other.values_);
        }

        /**
         * @brief 与另一映射交换全部元素。
         */
        void swap(basic_concurrent_ordered_map &other) {
            if (this == &other) {
                return;
            }
            foundation::concurrency::unique_lock transfer_lock(transfer_mutex_);
            foundation::concurrency::unique_lock left_lock(mutex_);
            foundation::concurrency::unique_lock right_lock(other.mutex_);
            values_.swap(other.values_);
        }

        /**
         * @brief 删除满足谓词的元素。
         */
        template <typename Pred>
        size_type erase_if(Pred &&pred) {
            foundation::concurrency::unique_lock lock(mutex_);
            size_type removed = 0;
            for (auto it = values_.begin(); it != values_.end();) {
                if (pred(*it)) {
                    it = values_.erase(it);
                    ++removed;
                } else {
                    ++it;
                }
            }
            return removed;
        }

        /**
         * @brief 清空映射。
         */
        void clear() {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.clear();
        }

        /**
         * @brief 返回按键排序的元素副本。
         */
        snapshot_type snapshot() const {
            foundation::concurrency::shared_lock lock(mutex_);
            snapshot_type result;
            result.reserve(values_.size());
            for (const auto &value: values_) {
                result.push_back(value);
            }
            return result;
        }

        /**
         * @brief 返回可在锁外遍历的受保护有序快照。
         */
        protected_snapshot_guard protected_snapshot() const {
            return snapshots_.publish(snapshot());
        }

        /**
         * @brief 依次访问按键排序的元素副本。
         */
        template <typename Fn>
        void for_each(Fn &&fn) const {
            auto values = snapshot();
            for (const auto &value: values) {
                fn(value);
            }
        }

        /**
         * @brief 返回当前元素数。
         */
        size_type size() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.size();
        }

        /**
         * @brief 检查映射是否为空。
         */
        bool empty() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.empty();
        }

        /**
         * @brief 返回可容纳的最大元素数。
         */
        size_type max_size() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.max_size();
        }

        /**
         * @brief 返回键比较器副本。
         */
        key_compare key_comp() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.key_comp();
        }

        /**
         * @brief 返回分配器副本。
         */
        allocator_type get_allocator() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.get_allocator();
        }

    private:
        inline static foundation::concurrency::mutex transfer_mutex_{};
        mutable foundation::concurrency::shared_mutex mutex_;
        map_type values_;
        hazard_snapshot_cache<snapshot_type> snapshots_;
    };
}

namespace rainy::foundation::collections::concurrency {
    /**
     * @brief 键有序且唯一的并发映射。
     */
    template <typename Key, typename Mapped, typename Compare = functional::less<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class concurrent_map : public implements::basic_concurrent_ordered_map<false, Key, Mapped, Compare, Allocator> {
    public:
        using base = implements::basic_concurrent_ordered_map<false, Key, Mapped, Compare, Allocator>;
        using base::base;
    };

    /**
     * @brief 键有序且允许重复键的并发映射。
     */
    template <typename Key, typename Mapped, typename Compare = functional::less<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class concurrent_multimap : public implements::basic_concurrent_ordered_map<true, Key, Mapped, Compare, Allocator> {
    public:
        using base = implements::basic_concurrent_ordered_map<true, Key, Mapped, Compare, Allocator>;
        using base::base;
    };
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::concurrent_map;
    using foundation::collections::concurrency::concurrent_multimap;
}

#endif
