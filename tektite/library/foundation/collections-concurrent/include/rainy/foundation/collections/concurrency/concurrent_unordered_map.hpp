#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_UNORDERED_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_UNORDERED_MAP_HPP

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/foundation/collections/concurrency/implements/hazard_snapshot.hpp>
#include <rainy/foundation/collections/unordered_map.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>

namespace rainy::foundation::collections::implements {
    /**
     * @brief 按键分段加锁的并发映射。
     * @tparam Multi 是否允许重复键
     * @tparam Key 键类型
     * @tparam Mapped 值类型
     * @tparam Hash 哈希函数
     * @tparam KeyEqual 键相等比较器
     * @tparam Allocator 分配器
     * @attention 查询通过输出参数复制值；容器不向锁外暴露元素引用。析构时不得有并发访问。
     */
    template <bool Multi, typename Key, typename Mapped, typename Hash = utility::hash<Key>,
              typename KeyEqual = functional::equal<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class basic_concurrent_unordered_map {
    private:
        static constexpr decltype(sizeof(0)) stripe_count = 64;

    public:
        using key_type = Key;
        using mapped_type = Mapped;
        using size_type = decltype(sizeof(0));
        using value_type = core::container::pair<const key_type, mapped_type>;
        using hasher = Hash;
        using key_equal = KeyEqual;
        using allocator_type = Allocator;
        using map_type = foundation::collections::implements::unordered_map<Multi, Key, Mapped, Hash, KeyEqual, Allocator>;
        using node_type = typename map_type::node_type;
        using snapshot_type = core::collections::vector<value_type>;
        using protected_snapshot_guard = typename hazard_snapshot_cache<snapshot_type>::guard;

        /**
         * @brief 在持锁视图内遍历所有分段的只读迭代器。
         */
        class const_iterator {
        public:
            const_iterator() = default;

            auto operator*() const {
                return *current_;
            }

            const_iterator &operator++() {
                ++current_;
                skip_empty();
                return *this;
            }

            const_iterator operator++(int) {
                auto previous = *this;
                ++*this;
                return previous;
            }

            bool operator==(const const_iterator &other) const {
                return owner_ == other.owner_ && index_ == other.index_ && (index_ == stripe_count || current_ == other.current_);
            }

            bool operator!=(const const_iterator &other) const {
                return !(*this == other);
            }

        private:
            friend class basic_concurrent_unordered_map;
            const_iterator(const basic_concurrent_unordered_map *owner, size_type index, typename map_type::const_iterator current) :
                owner_(owner), index_(index), current_(current) {
                skip_empty();
            }

            void skip_empty() {
                while (index_ < stripe_count) {
                    const map_type &values = owner_->stripes_[index_].values;
                    if (current_ != values.end()) {
                        return;
                    }
                    ++index_;
                    if (index_ < stripe_count) {
                        current_ = static_cast<const map_type &>(owner_->stripes_[index_].values).begin();
                    }
                }
            }

            const basic_concurrent_unordered_map *owner_ = nullptr;
            size_type index_ = stripe_count;
            typename map_type::const_iterator current_{};
        };

        /**
         * @brief 持有所有分段锁的只读遍历视图。
         * @attention 迭代器不得在视图析构后使用；持有视图时不得再次调用会锁定分段的成员函数。
         */
        class read_guard {
        public:
            explicit read_guard(const basic_concurrent_unordered_map &owner) : owner_(owner) {
                for (size_type index = 0; index < stripe_count; ++index) {
                    locks_[index] = foundation::concurrency::unique_lock(owner.stripes_[index].mutex);
                }
            }

            const_iterator begin() const {
                return const_iterator(&owner_, 0, static_cast<const map_type &>(owner_.stripes_[0].values).begin());
            }

            const_iterator end() const {
                return const_iterator(&owner_, stripe_count, typename map_type::const_iterator{});
            }

        private:
            const basic_concurrent_unordered_map &owner_;
            foundation::concurrency::unique_lock<foundation::concurrency::mutex> locks_[stripe_count];
        };

        basic_concurrent_unordered_map() = default;

        /**
         * @brief 构造至少具有指定总桶数的空映射。
         * @param count 目标总桶数
         */
        explicit basic_concurrent_unordered_map(size_type count) {
            rehash(count);
        }

        /**
         * @brief 从迭代器区间构造映射。
         * @param first 起始迭代器
         * @param last 结束迭代器
         * @param count 目标总桶数
         */
        template <typename Iter>
        basic_concurrent_unordered_map(Iter first, Iter last, size_type count = 0) {
            if (count) {
                rehash(count);
            }
            insert(first, last);
        }

        basic_concurrent_unordered_map(const basic_concurrent_unordered_map &) = delete;
        basic_concurrent_unordered_map &operator=(const basic_concurrent_unordered_map &) = delete;

        /**
         * @brief 获取持有所有分段锁的只读遍历视图。
         */
        read_guard read() const {
            return read_guard(*this);
        }

        /**
         * @brief 插入不存在的键。
         * @param key 键
         * @param args 值构造参数
         * @return 插入成功时返回 true
         */
        template <typename... Args>
        bool try_emplace(const key_type &key, Args &&...args)
            requires(!Multi)
        {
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
            auto &part = stripe_for(value.first);
            foundation::concurrency::unique_lock lock(part.mutex);
            const bool inserted = part.values.insert(value).second;
            if (inserted) {
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            }
            return inserted;
        }

        /**
         * @brief 移动插入一个键值对。
         * @param value 键值对
         * @return 插入成功时返回 true
         */
        bool insert(value_type &&value) {
            auto &part = stripe_for(value.first);
            foundation::concurrency::unique_lock lock(part.mutex);
            const bool inserted = part.values.insert(utility::move(value)).second;
            if (inserted) {
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            }
            return inserted;
        }

        /**
         * @brief 插入从映射中提取的节点。
         * @param node 待插入节点；唯一键冲突时保留该节点
         * @return 插入成功时返回 true
         */
        bool insert(node_type &node) {
            if (node.empty()) {
                return false;
            }
            auto &part = stripe_for(node.key());
            foundation::concurrency::unique_lock lock(part.mutex);
            auto result = part.values.insert(utility::move(node));
            if (result.inserted) {
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
                return true;
            }
            node = utility::move(result.node);
            return false;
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
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            const bool inserted = part.values.emplace(key, utility::forward<Value>(value)).second;
            if (inserted) {
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            }
            return inserted;
        }

        /**
         * @brief 插入或替换键对应的值。
         * @param key 键
         * @param value 新值
         * @return 插入新键时返回 true
         */
        template <typename Value>
        bool insert_or_assign(const key_type &key, Value &&value)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it != part.values.end()) {
                it->second = utility::forward<Value>(value);
                return false;
            }
            const bool inserted = part.values.emplace(key, utility::forward<Value>(value)).second;
            if (inserted) {
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            }
            return inserted;
        }

        /**
         * @brief 仅在键不存在时插入值。
         * @param key 键
         * @param value 值
         * @return 插入成功时返回 true
         */
        bool put_if_absent(const key_type &key, const mapped_type &value)
            requires(!Multi)
        {
            return try_emplace(key, value);
        }

        /**
         * @brief 仅在键对应指定值时删除。
         * @param key 键
         * @param expected 预期值
         * @return 删除成功时返回 true
         */
        bool erase_if_equal(const key_type &key, const mapped_type &expected)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end() || !(it->second == expected)) {
                return false;
            }
            part.values.erase(it);
            size_.fetch_sub(1, core::concurrency::memory_order_relaxed);
            return true;
        }

        /**
         * @brief 仅在键对应预期值时替换。
         * @param key 键
         * @param expected 预期值
         * @param replacement 新值
         * @return 替换成功时返回 true
         */
        bool replace_if_equal(const key_type &key, const mapped_type &expected, const mapped_type &replacement)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end() || !(it->second == expected)) {
                return false;
            }
            it->second = replacement;
            return true;
        }

        /**
         * @brief 仅在键存在时替换其值。
         * @param key 键
         * @param replacement 新值
         * @return 替换成功时返回 true
         */
        bool replace(const key_type &key, const mapped_type &replacement)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                return false;
            }
            it->second = replacement;
            return true;
        }

        /**
         * @brief 在键不存在时计算并插入值。
         * @param key 键
         * @param fn 接收键并返回新值的函数
         * @return 键对应的值副本
         * @attention 回调执行时持有该键所在分段的锁，不得再次访问此分段。
         */
        template <typename Fn>
        mapped_type compute_if_absent(const key_type &key, Fn &&fn)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it != part.values.end()) {
                return it->second;
            }
            mapped_type value = utility::forward<Fn>(fn)(key);
            part.values.emplace(key, value);
            size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            return value;
        }

        /**
         * @brief 在键存在时计算并保存新值。
         * @param key 键
         * @param fn 接收现有值并返回新值的函数
         * @return 键存在时返回 true
         * @attention 回调执行时持有该键所在分段的锁，不得再次访问此分段。
         */
        template <typename Fn>
        bool compute_if_present(const key_type &key, Fn &&fn)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                return false;
            }
            mapped_type replacement = utility::forward<Fn>(fn)(static_cast<const mapped_type &>(it->second));
            it->second = utility::move(replacement);
            return true;
        }

        /**
         * @brief 根据键与现有值计算并保存新值。
         * @param key 键
         * @param fn 接收键与现有值指针并返回新值的函数；键不存在时指针为空
         * @return 新值副本
         * @attention 回调执行时持有该键所在分段的锁，不得再次访问此分段。
         */
        template <typename Fn>
        mapped_type compute(const key_type &key, Fn &&fn)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            const mapped_type *current = it == part.values.end() ? nullptr : &it->second;
            mapped_type replacement = utility::forward<Fn>(fn)(key, current);
            if (current) {
                it->second = replacement;
            } else {
                part.values.emplace(key, replacement);
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
            }
            return replacement;
        }

        /**
         * @brief 按键原子归并一个值。
         * @param key 键
         * @param value 待归并值
         * @param fn 接收现有值和待归并值并返回新值的函数
         * @return 归并后的值副本
         * @attention 回调执行时持有该键所在分段的锁，不得再次访问此分段。
         */
        template <typename Fn>
        mapped_type merge_value(const key_type &key, const mapped_type &value, Fn &&fn)
            requires(!Multi)
        {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            if (it == part.values.end()) {
                part.values.emplace(key, value);
                size_.fetch_add(1, core::concurrency::memory_order_relaxed);
                return value;
            }
            mapped_type replacement = utility::forward<Fn>(fn)(it->second, value);
            it->second = replacement;
            return replacement;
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
         * @brief 返回指定键的值副本，键不存在时返回默认值。
         * @param key 键
         * @param fallback 默认值
         */
        mapped_type get_or_default(const key_type &key, const mapped_type &fallback) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            return it == part.values.end() ? fallback : it->second;
        }

        /**
         * @brief 复制具有指定键的所有值。
         * @param key 键
         * @return 值副本集合
         */
        core::collections::vector<mapped_type> equal_range_copy(const key_type &key) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            core::collections::vector<mapped_type> result;
            auto range = part.values.equal_range(key);
            for (auto it = range.first; it != range.second; ++it) {
                result.push_back(it->second);
            }
            return result;
        }

        /**
         * @brief 获取指定键的值副本。
         * @param key 键
         * @return 值副本
         */
        mapped_type at(const key_type &key) const
            requires(!Multi)
        {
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
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            return part.values.count(key);
        }

        /**
         * @brief 删除键。
         * @param key 键
         * @return 删除成功时返回 true
         */
        size_type erase(const key_type &key) {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            const size_type removed = part.values.erase(key);
            if (removed != 0) {
                size_.fetch_sub(removed, core::concurrency::memory_order_relaxed);
            }
            return removed;
        }

        /**
         * @brief 提取指定键对应的一个节点。
         * @param key 键
         * @return 提取的节点；键不存在时为空
         */
        node_type extract(const key_type &key) {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto result = part.values.extract(key);
            if (!result.empty()) {
                size_.fetch_sub(1, core::concurrency::memory_order_relaxed);
            }
            return result;
        }

        /**
         * @brief 将另一映射中可插入的节点转移到当前映射。
         * @param other 源映射
         * @attention 转移期间同时锁定两个映射的所有分段。
         */
        void merge(basic_concurrent_unordered_map &other) {
            if (this == &other) {
                return;
            }
            foundation::concurrency::unique_lock transfer_lock(transfer_mutex_);
            auto destination_guard = read();
            auto source_guard = other.read();
            for (auto &source: other.stripes_) {
                for (auto it = source.values.begin(); it != source.values.end();) {
                    auto current = it++;
                    auto &destination = stripe_for(current->first);
                    if constexpr (!Multi) {
                        if (destination.values.contains(current->first)) {
                            continue;
                        }
                    }
                    destination.values.reserve(destination.values.size() + 1);
                    auto node = source.values.extract(current);
                    try {
                        auto result = destination.values.insert(utility::move(node));
                        if (result.inserted) {
                            size_.fetch_add(1, core::concurrency::memory_order_relaxed);
                            other.size_.fetch_sub(1, core::concurrency::memory_order_relaxed);
                        } else {
                            source.values.insert(utility::move(result.node));
                        }
                    } catch (...) {
                        if (!node.empty()) {
                            source.values.insert(utility::move(node));
                        }
                        throw;
                    }
                }
            }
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
         * @brief 返回可脱离分段锁遍历的受保护快照。
         * @return 在视图存活期间不会被回收的键值对副本
         */
        protected_snapshot_guard protected_snapshot() const {
            return snapshots_.publish(snapshot());
        }

        /**
         * @brief 依次访问复制得到的键值对。
         * @param fn 接收键值对的函数
         * @attention 分段之间的复制不是全局同一时刻的快照。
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
         * @brief 返回哈希函数副本。
         */
        hasher hash_function() const {
            return hasher_;
        }

        /**
         * @brief 返回键相等比较器副本。
         */
        key_equal key_eq() const {
            return key_equal_;
        }

        /**
         * @brief 返回分配器副本。
         */
        allocator_type get_allocator() const {
            foundation::concurrency::unique_lock lock(stripes_[0].mutex);
            return stripes_[0].values.get_allocator();
        }

        /**
         * @brief 返回各分段底层桶数量之和。
         */
        size_type bucket_count() const {
            size_type result = 0;
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                result += part.values.bucket_count();
            }
            return result;
        }

        /**
         * @brief 返回可表示的最大桶数量。
         */
        static constexpr size_type max_bucket_count() noexcept {
            return static_cast<size_type>(-1);
        }

        /**
         * @brief 返回指定键当前所在的全局桶编号。
         * @param key 键
         * @attention 其他线程重新哈希后，桶编号可能改变。
         */
        size_type bucket(const key_type &key) const {
            const size_type selected = hasher_(key) % stripe_count;
            size_type offset = 0;
            for (size_type index = 0; index < selected; ++index) {
                foundation::concurrency::unique_lock lock(stripes_[index].mutex);
                offset += stripes_[index].values.bucket_count();
            }
            auto &part = stripes_[selected];
            foundation::concurrency::unique_lock lock(part.mutex);
            return offset + part.values.bucket(key);
        }

        /**
         * @brief 返回当前全局桶中的元素数量。
         * @param index 桶编号
         * @attention 其他线程重新哈希后，桶编号可能改变。
         */
        size_type bucket_size(size_type index) const {
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                const size_type count = part.values.bucket_count();
                if (index < count) {
                    return part.values.bucket_size(index);
                }
                index -= count;
            }
            core::exceptions::logic::throw_out_of_range("concurrent_unordered_map::bucket_size: bucket not found");
        }

        /**
         * @brief 返回当前元素数与桶数之比。
         */
        float load_factor() const {
            const size_type buckets = bucket_count();
            return buckets ? static_cast<float>(size()) / static_cast<float>(buckets) : 0.0f;
        }

        /**
         * @brief 返回每个分段的最大装载因子。
         */
        float max_load_factor() const {
            foundation::concurrency::unique_lock lock(stripes_[0].mutex);
            return stripes_[0].values.max_load_factor();
        }

        /**
         * @brief 设置每个分段的最大装载因子。
         * @param value 新的最大装载因子
         */
        void max_load_factor(float value) {
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                part.values.max_load_factor(value);
            }
        }

        /**
         * @brief 为所有分段预留总计至少 count 个元素的容量。
         * @param count 预期元素数
         */
        void reserve(size_type count) {
            const size_type per_stripe = count / stripe_count + (count % stripe_count != 0);
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                part.values.reserve(per_stripe);
            }
        }

        /**
         * @brief 调整各分段底层桶数量。
         * @param count 目标总桶数
         */
        void rehash(size_type count) {
            const size_type per_stripe = count / stripe_count + (count % stripe_count != 0);
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                part.values.rehash(per_stripe);
            }
        }

        /**
         * @brief 检查映射是否为空。
         */
        bool empty() const noexcept {
            return size() == 0;
        }

    private:
        struct stripe {
            mutable foundation::concurrency::mutex mutex;
            map_type values;
        };

        stripe &stripe_for(const key_type &key) const {
            return stripes_[hasher_(key) % stripe_count];
        }

        mutable stripe stripes_[stripe_count];
        inline static foundation::concurrency::mutex transfer_mutex_{};
        Hash hasher_{};
        KeyEqual key_equal_{};
        core::concurrency::atomic<size_type> size_{0};
        hazard_snapshot_cache<snapshot_type> snapshots_;
    };

}

namespace rainy::foundation::collections::concurrency {
    /**
     * @brief 按键分段加锁且键唯一的无序映射。
     * @tparam Key 键类型
     * @tparam Mapped 值类型
     * @tparam Hash 哈希函数
     * @tparam KeyEqual 键相等比较器
     * @tparam Allocator 分配器
     */
    template <typename Key, typename Mapped, typename Hash = utility::hash<Key>, typename KeyEqual = functional::equal<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class concurrent_unordered_map : public implements::basic_concurrent_unordered_map<false, Key, Mapped, Hash, KeyEqual, Allocator> {
    public:
        using base = implements::basic_concurrent_unordered_map<false, Key, Mapped, Hash, KeyEqual, Allocator>;
        using base::base;
    };

    /**
     * @brief 按键分段加锁且允许重复键的无序映射。
     * @tparam Key 键类型
     * @tparam Mapped 值类型
     * @tparam Hash 哈希函数
     * @tparam KeyEqual 键相等比较器
     * @tparam Allocator 分配器
     */
    template <typename Key, typename Mapped, typename Hash = utility::hash<Key>, typename KeyEqual = functional::equal<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class concurrent_unordered_multimap
        : public implements::basic_concurrent_unordered_map<true, Key, Mapped, Hash, KeyEqual, Allocator> {
    public:
        using base = implements::basic_concurrent_unordered_map<true, Key, Mapped, Hash, KeyEqual, Allocator>;
        using base::base;
    };
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::concurrent_unordered_map;
    using foundation::collections::concurrency::concurrent_unordered_multimap;
}

#endif
