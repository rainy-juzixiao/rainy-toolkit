#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_LIST_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_LIST_HPP

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/foundation/collections/concurrency/implements/hazard_snapshot.hpp>
#include <rainy/foundation/collections/list.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/concurrency/shared_mutex.hpp>

namespace rainy::foundation::collections::concurrency {
    /**
     * @brief 支持双向迭代的并发链表。
     * @tparam Ty 元素类型
     * @attention 迭代器只在持有 read_guard 或 write_guard 时有效。析构时不得有并发访问。
     */
    template <typename Ty>
    class list {
    public:
        using value_type = Ty;
        using container_type = foundation::collections::list<Ty>;
        using size_type = typename container_type::size_type;
        using allocator_type = typename container_type::allocator_type;
        using reference = typename container_type::reference;
        using const_reference = typename container_type::const_reference;
        using iterator = typename container_type::iterator;
        using const_iterator = typename container_type::const_iterator;
        using reverse_iterator = typename container_type::reverse_iterator;
        using const_reverse_iterator = typename container_type::const_reverse_iterator;
        using snapshot_type = core::collections::vector<value_type>;
        using protected_snapshot_guard = typename implements::hazard_snapshot_cache<snapshot_type>::guard;

        /**
         * @brief 持有共享锁的双向只读迭代视图。
         */
        class read_guard {
        public:
            explicit read_guard(const list &owner) : lock_(owner.mutex_), values_(owner.values_) {
            }

            const_iterator begin() const noexcept {
                return values_.begin();
            }

            const_iterator end() const noexcept {
                return values_.end();
            }

            const_iterator cbegin() const noexcept {
                return values_.cbegin();
            }

            const_iterator cend() const noexcept {
                return values_.cend();
            }

            auto rbegin() const noexcept {
                return values_.rbegin();
            }

            auto rend() const noexcept {
                return values_.rend();
            }

            auto crbegin() const noexcept {
                return values_.crbegin();
            }

            auto crend() const noexcept {
                return values_.crend();
            }

            const container_type *operator->() const noexcept {
                return &values_;
            }

            const container_type &operator*() const noexcept {
                return values_;
            }

        private:
            foundation::concurrency::shared_lock<foundation::concurrency::shared_mutex> lock_;
            const container_type &values_;
        };

        /**
         * @brief 持有独占锁的双向可写迭代视图。
         */
        class write_guard {
        public:
            explicit write_guard(list &owner) : lock_(owner.mutex_), values_(owner.values_) {
            }

            iterator begin() noexcept {
                return values_.begin();
            }

            iterator end() noexcept {
                return values_.end();
            }

            const_iterator cbegin() const noexcept {
                return values_.cbegin();
            }

            const_iterator cend() const noexcept {
                return values_.cend();
            }

            auto rbegin() noexcept {
                return values_.rbegin();
            }

            auto rend() noexcept {
                return values_.rend();
            }

            auto crbegin() const noexcept {
                return values_.crbegin();
            }

            auto crend() const noexcept {
                return values_.crend();
            }

            /**
             * @brief 在指定位置插入范围中的元素。
             * @param position 插入位置
             * @param range 输入范围
             */
            template <typename Range>
            void insert_range(const_iterator position, Range &&range) {
                for (auto &&value: range) {
                    values_.insert(position, value);
                }
            }

            container_type *operator->() noexcept {
                return &values_;
            }

            container_type &operator*() noexcept {
                return values_;
            }

        private:
            foundation::concurrency::unique_lock<foundation::concurrency::shared_mutex> lock_;
            container_type &values_;
        };

        list() = default;

        /**
         * @brief 构造包含 count 个默认值的链表。
         * @param count 元素数量
         */
        explicit list(size_type count) : values_(count) {
        }

        /**
         * @brief 构造包含 count 个指定值的链表。
         * @param count 元素数量
         * @param value 元素值
         */
        list(size_type count, const value_type &value) : values_(count, value) {
        }

        /**
         * @brief 从迭代器区间构造链表。
         * @param first 起始迭代器
         * @param last 结束迭代器
         */
        template <typename Iter, type_traits::other_trans::enable_if_t<type_traits::extras::iterators::is_iterator_v<Iter>, int> = 0>
        list(Iter first, Iter last) : values_(first, last) {
        }

        /**
         * @brief 从另一链表复制元素。
         * @param other 源链表
         */
        list(const list &other) {
            auto copied = other.snapshot();
            for (const auto &value: copied) {
                values_.push_back(value);
            }
        }

        /**
         * @brief 从另一链表转移节点。
         * @param other 源链表
         */
        list(list &&other) {
            foundation::concurrency::unique_lock lock(other.mutex_);
            values_.splice(values_.end(), other.values_);
        }

        /**
         * @brief 复制另一链表的元素。
         * @param other 源链表
         * @return 当前链表
         */
        list &operator=(const list &other) {
            if (this != &other) {
                assign_range(other.snapshot());
            }
            return *this;
        }

        /**
         * @brief 转移另一链表的节点。
         * @param other 源链表
         * @return 当前链表
         */
        list &operator=(list &&other) {
            if (this != &other) {
                with_both(other, [](container_type &left, container_type &right) {
                    left.clear();
                    left.splice(left.end(), right);
                });
            }
            return *this;
        }

        /**
         * @brief 获取持有共享锁的只读视图。
         * @return 只读视图
         */
        read_guard read() const {
            return read_guard(*this);
        }

        /**
         * @brief 获取持有独占锁的可写视图。
         * @return 可写视图
         */
        write_guard write() {
            return write_guard(*this);
        }

        /**
         * @brief 返回分配器副本。
         */
        allocator_type get_allocator() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.get_allocator();
        }

        /**
         * @brief 返回元素数量。
         */
        size_type size() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.size();
        }

        /**
         * @brief 返回最大元素数。
         */
        size_type max_size() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.max_size();
        }

        /**
         * @brief 检查链表是否为空。
         */
        bool empty() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.empty();
        }

        /**
         * @brief 返回首元素副本。
         */
        value_type front() const {
            foundation::concurrency::shared_lock lock(mutex_);
            if (values_.empty()) {
                core::exceptions::logic::throw_out_of_range("concurrent list: empty");
            }
            return values_.front();
        }

        /**
         * @brief 返回末元素副本。
         */
        value_type back() const {
            foundation::concurrency::shared_lock lock(mutex_);
            if (values_.empty()) {
                core::exceptions::logic::throw_out_of_range("concurrent list: empty");
            }
            return values_.back();
        }

        /**
         * @brief 在头部构造元素。
         * @param args 元素构造参数
         */
        template <typename... Args>
        void emplace_front(Args &&...args) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.emplace_front(utility::forward<Args>(args)...);
        }

        /**
         * @brief 在尾部构造元素。
         * @param args 元素构造参数
         */
        template <typename... Args>
        void emplace_back(Args &&...args) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.emplace_back(utility::forward<Args>(args)...);
        }

        /**
         * @brief 在头部插入元素。
         * @param value 元素值
         */
        void push_front(const value_type &value) {
            emplace_front(value);
        }

        void push_front(value_type &&value) {
            emplace_front(utility::move(value));
        }

        /**
         * @brief 在尾部插入元素。
         * @param value 元素值
         */
        void push_back(const value_type &value) {
            emplace_back(value);
        }

        void push_back(value_type &&value) {
            emplace_back(utility::move(value));
        }

        /**
         * @brief 移除头部元素并写入输出参数。
         * @param output 接收被移除元素的对象
         * @return 链表非空时返回 true
         */
        bool try_pop_front(value_type &output) {
            foundation::concurrency::unique_lock lock(mutex_);
            if (values_.empty()) {
                return false;
            }
            output = utility::move(values_.front());
            values_.pop_front();
            return true;
        }

        /**
         * @brief 移除尾部元素并写入输出参数。
         * @param output 接收被移除元素的对象
         * @return 链表非空时返回 true
         */
        bool try_pop_back(value_type &output) {
            foundation::concurrency::unique_lock lock(mutex_);
            if (values_.empty()) {
                return false;
            }
            output = utility::move(values_.back());
            values_.pop_back();
            return true;
        }

        /**
         * @brief 移除首元素。空链表保持不变。
         */
        void pop_front() {
            foundation::concurrency::unique_lock lock(mutex_);
            if (!values_.empty()) {
                values_.pop_front();
            }
        }

        /**
         * @brief 移除末元素。空链表保持不变。
         */
        void pop_back() {
            foundation::concurrency::unique_lock lock(mutex_);
            if (!values_.empty()) {
                values_.pop_back();
            }
        }

        /**
         * @brief 调整元素数量。
         * @param count 新的元素数量
         */
        void resize(size_type count) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.resize(count);
        }

        /**
         * @brief 调整元素数量并以 value 填充新增元素。
         * @param count 新的元素数量
         * @param value 填充值
         */
        void resize(size_type count, const value_type &value) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.resize(count, value);
        }

        /**
         * @brief 将链表替换为指定范围。
         * @param range 输入范围
         */
        template <typename Range>
        void assign_range(Range &&range) {
            container_type replacement;
            for (auto &&value: range) {
                replacement.push_back(value);
            }
            foundation::concurrency::unique_lock lock(mutex_);
            values_.swap(replacement);
        }

        /**
         * @brief 用指定值替换全部元素。
         * @param count 元素数量
         * @param value 元素值
         */
        void assign(size_type count, const value_type &value) {
            container_type replacement(count, value);
            foundation::concurrency::unique_lock lock(mutex_);
            values_.swap(replacement);
        }

        /**
         * @brief 用迭代器区间替换全部元素。
         * @param first 起始迭代器
         * @param last 结束迭代器
         */
        template <typename Iter>
        void assign(Iter first, Iter last) {
            container_type replacement(first, last);
            foundation::concurrency::unique_lock lock(mutex_);
            values_.swap(replacement);
        }

        /**
         * @brief 将范围追加到末尾。
         * @param range 输入范围
         */
        template <typename Range>
        void append_range(Range &&range) {
            foundation::concurrency::unique_lock lock(mutex_);
            for (auto &&value: range) {
                values_.push_back(value);
            }
        }

        /**
         * @brief 将范围插入到首部并保持输入顺序。
         * @param range 输入范围
         */
        template <typename Range>
        void prepend_range(Range &&range) {
            container_type prefix;
            for (auto &&value: range) {
                prefix.push_back(value);
            }
            foundation::concurrency::unique_lock lock(mutex_);
            values_.splice(values_.begin(), prefix);
        }

        /**
         * @brief 移除与 value 相等的元素。
         * @param value 比较值
         * @return 移除的元素数
         */
        size_type remove(const value_type &value) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.remove(value);
        }

        /**
         * @brief 移除满足谓词的元素。
         * @param pred 谓词
         * @return 移除的元素数
         */
        template <typename Pred>
        size_type remove_if(Pred &&pred) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.remove_if(utility::forward<Pred>(pred));
        }

        /**
         * @brief 移除相邻的重复元素。
         * @return 移除的元素数
         */
        size_type unique() {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.unique();
        }

        /**
         * @brief 移除谓词判定相等的相邻元素。
         * @param pred 二元谓词
         * @return 移除的元素数
         */
        template <typename Pred>
        size_type unique(Pred &&pred) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.unique(utility::forward<Pred>(pred));
        }

        /**
         * @brief 反转元素顺序。
         */
        void reverse() {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.reverse();
        }

        /**
         * @brief 按默认比较器排序。
         */
        void sort() {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.sort();
        }

        /**
         * @brief 使用比较器排序。
         * @param comp 比较器
         */
        template <typename Compare>
        void sort(Compare &&comp) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.sort(utility::forward<Compare>(comp));
        }

        /**
         * @brief 在锁保护下同时访问两个链表。
         * @param other 另一链表
         * @param fn 接收两个底层链表引用的函数
         * @attention 不得将引用或迭代器从回调中保存到锁的作用域之外。
         */
        template <typename Fn>
        void with_both(list &other, Fn &&fn) {
            if (this == &other) {
                foundation::concurrency::unique_lock lock(mutex_);
                utility::forward<Fn>(fn)(values_, values_);
                return;
            }
            foundation::concurrency::unique_lock transfer_lock(transfer_mutex_);
            foundation::concurrency::unique_lock left_lock(mutex_);
            foundation::concurrency::unique_lock right_lock(other.mutex_);
            utility::forward<Fn>(fn)(values_, other.values_);
        }

        /**
         * @brief 比较两个链表的元素是否相等。
         * @param other 另一链表
         * @return 元素序列相等时返回 true
         */
        bool equals(const list &other) const {
            if (this == &other) {
                return true;
            }
            foundation::concurrency::unique_lock transfer_lock(transfer_mutex_);
            foundation::concurrency::shared_lock left_lock(mutex_);
            foundation::concurrency::shared_lock right_lock(other.mutex_);
            if (values_.size() != other.values_.size()) {
                return false;
            }
            auto left = values_.begin();
            auto right = other.values_.begin();
            for (; left != values_.end(); ++left, ++right) {
                if (!(*left == *right)) {
                    return false;
                }
            }
            return true;
        }

        /**
         * @brief 按词典顺序比较两个链表。
         * @param other 另一链表
         * @return 当前链表较小时返回 true
         */
        bool less(const list &other) const {
            if (this == &other) {
                return false;
            }
            foundation::concurrency::unique_lock transfer_lock(transfer_mutex_);
            foundation::concurrency::shared_lock left_lock(mutex_);
            foundation::concurrency::shared_lock right_lock(other.mutex_);
            return values_ < other.values_;
        }

        /**
         * @brief 与另一链表交换元素。
         * @param other 另一链表
         */
        void swap(list &other) {
            if (this == &other) {
                return;
            }
            with_both(other, [](container_type &left, container_type &right) { left.swap(right); });
        }

        /**
         * @brief 将另一已排序链表归并到当前链表。
         * @param other 源链表
         */
        void merge(list &other) {
            if (this == &other) {
                return;
            }
            with_both(other, [](container_type &left, container_type &right) { left.merge(right); });
        }

        /**
         * @brief 按比较器归并另一已排序链表。
         * @param other 源链表
         * @param comp 比较器
         */
        template <typename Compare>
        void merge(list &other, Compare &&comp) {
            if (this == &other) {
                return;
            }
            with_both(other, [&comp](container_type &left, container_type &right) { left.merge(right, comp); });
        }

        /**
         * @brief 将另一链表的节点拼接到指定位置。
         * @param position 从零开始的插入位置
         * @param other 源链表
         */
        void splice(size_type position, list &other) {
            if (this == &other) {
                return;
            }
            with_both(other, [position](container_type &left, container_type &right) {
                auto it = left.begin();
                for (size_type i = 0; i < position && it != left.end(); ++i) {
                    ++it;
                }
                left.splice(it, right);
            });
        }

        /**
         * @brief 将另一链表中的指定区间拼接到当前位置。
         * @param position 当前链表的插入位置
         * @param other 源链表
         * @param first 源链表的起始位置
         * @param count 最大移动元素数
         */
        void splice(size_type position, list &other, size_type first, size_type count) {
            with_both(other, [position, first, count](container_type &left, container_type &right) {
                auto where = iterator_at(left, position);
                auto begin = iterator_at(right, first);
                auto end = begin;
                for (size_type i = 0; i < count && end != right.end(); ++i) {
                    ++end;
                }
                if (&left == &right) {
                    for (auto it = begin; it != end; ++it) {
                        if (it == where) {
                            return;
                        }
                    }
                }
                left.splice(where, right, begin, end);
            });
        }

        /**
         * @brief 清空链表。
         */
        void clear() {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.clear();
        }

        /**
         * @brief 按链表顺序复制所有元素。
         * @return 元素副本集合
         */
        core::collections::vector<value_type> snapshot() const {
            foundation::concurrency::shared_lock lock(mutex_);
            core::collections::vector<value_type> result;
            result.reserve(values_.size());
            for (const auto &value: values_) {
                result.push_back(value);
            }
            return result;
        }

        /**
         * @brief 返回可脱离链表锁遍历的受保护快照。
         * @return 在视图存活期间不会被回收的元素副本
         */
        protected_snapshot_guard protected_snapshot() const {
            return snapshots_.publish(snapshot());
        }

    private:
        static iterator iterator_at(container_type &values, size_type index) {
            auto it = values.begin();
            for (size_type i = 0; i < index && it != values.end(); ++i) {
                ++it;
            }
            return it;
        }

        inline static foundation::concurrency::mutex transfer_mutex_{};
        mutable foundation::concurrency::shared_mutex mutex_;
        container_type values_;
        implements::hazard_snapshot_cache<snapshot_type> snapshots_;
    };

    template <typename Ty>
    bool operator==(const list<Ty> &left, const list<Ty> &right) {
        return left.equals(right);
    }

    template <typename Ty>
    bool operator!=(const list<Ty> &left, const list<Ty> &right) {
        return !left.equals(right);
    }

    template <typename Ty>
    bool operator<(const list<Ty> &left, const list<Ty> &right) {
        return left.less(right);
    }

    template <typename Ty>
    bool operator>(const list<Ty> &left, const list<Ty> &right) {
        return right.less(left);
    }

    template <typename Ty>
    bool operator<=(const list<Ty> &left, const list<Ty> &right) {
        return !right.less(left);
    }

    template <typename Ty>
    bool operator>=(const list<Ty> &left, const list<Ty> &right) {
        return !left.less(right);
    }

    template <typename Ty>
    void swap(list<Ty> &left, list<Ty> &right) {
        left.swap(right);
    }
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::list;
}

#endif
