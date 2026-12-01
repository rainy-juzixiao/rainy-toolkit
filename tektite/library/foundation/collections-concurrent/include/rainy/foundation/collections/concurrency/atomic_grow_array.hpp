#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_ATOMIC_GROW_ARRAY_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_ATOMIC_GROW_ARRAY_HPP

#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/core/utility/move_iterator.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>

namespace rainy::foundation::collections::concurrency {
    /**
     * @brief 按需扩展的并发索引数组。
     * @tparam Ty 元素类型，要求可默认构造
     * @attention 元素地址在扩容后保持稳定；调用方负责同步同一元素的读写。析构时不得有并发访问。
     */
    template <typename Ty>
    class atomic_grow_array {
    public:
        using value_type = Ty;
        using size_type = decltype(sizeof(0));
        using reference = value_type &;
        using const_reference = const value_type &;
        using pointer = value_type *;
        using const_pointer = const value_type *;

        class const_iterator {
        public:
            const_iterator(const atomic_grow_array *owner, size_type index) noexcept : owner_(owner), index_(index) {
            }
            const_reference operator*() const {
                return owner_->at(index_);
            }
            const_iterator &operator++() noexcept {
                ++index_;
                return *this;
            }
            bool operator==(const const_iterator &right) const noexcept {
                return owner_ == right.owner_ && index_ == right.index_;
            }
            bool operator!=(const const_iterator &right) const noexcept {
                return !(*this == right);
            }

        private:
            const atomic_grow_array *owner_;
            size_type index_;
        };

        class snapshot_view {
        public:
            snapshot_view(const atomic_grow_array *owner, size_type count) noexcept : owner_(owner), count_(count) {
            }
            const_iterator begin() const noexcept {
                return {owner_, 0};
            }
            const_iterator end() const noexcept {
                return {owner_, count_};
            }
            size_type size() const noexcept {
                return count_;
            }

        private:
            const atomic_grow_array *owner_;
            size_type count_;
        };

        atomic_grow_array() = default;
        atomic_grow_array(const atomic_grow_array &) = delete;
        atomic_grow_array &operator=(const atomic_grow_array &) = delete;

        ~atomic_grow_array() {
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            while (current) {
                auto *previous = current->previous;
                delete[] current->values;
                delete current;
                current = previous;
            }
        }

        /**
         * @brief 返回目前被访问过的最大索引加一。
         */
        size_type size() const noexcept {
            return size_.load(core::concurrency::memory_order_acquire);
        }

        /**
         * @brief 捕获当前逻辑大小用于遍历。
         * @return 固定结束位置的只读视图
         */
        snapshot_view snapshot() const noexcept {
            return {this, size()};
        }

        /**
         * @brief 检查数组是否为空。
         */
        bool empty() const noexcept {
            return size() == 0;
        }

        /**
         * @brief 返回可表示的最大元素数。
         */
        static constexpr size_type max_size() noexcept {
            return static_cast<size_type>(-1) - 1;
        }

        /**
         * @brief 返回已分配的元素容量。
         */
        size_type capacity() const noexcept {
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            return current ? current->capacity : 0;
        }

        /**
         * @brief 预先构造至少 count 个元素的存储，不改变逻辑大小。
         * @param count 需要的容量
         */
        void reserve(size_type count) {
            if (count > max_size()) {
                core::exceptions::logic::throw_length_error("atomic_grow_array: capacity exceeded");
            }
            if (count > capacity()) {
                grow(count - 1);
            }
        }

        /**
         * @brief 返回索引对应的元素，必要时扩容。
         * @param index 元素索引
         * @return 稳定的元素引用
         */
        value_type &operator[](size_type index) {
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            if (!current || index >= current->capacity) {
                current = grow(index);
            }
            size_type observed = size_.load(core::concurrency::memory_order_relaxed);
            while (observed <= index && !size_.compare_exchange_weak(observed, index + 1, core::concurrency::memory_order_release,
                                                                     core::concurrency::memory_order_relaxed)) {
            }
            while (index < current->start) {
                current = current->previous;
            }
            return current->values[index - current->start];
        }

        /**
         * @brief 在末尾追加元素，返回其稳定引用。
         * @param value 新元素
         * @return 新元素引用
         * @attention 返回前会发布索引；并发读取该元素需要调用方同步。
         */
        reference push_back(const value_type &value) {
            return append(value);
        }

        /**
         * @brief 在末尾追加元素，返回其稳定引用。
         * @param value 新元素
         * @return 新元素引用
         */
        reference push_back(value_type &&value) {
            return append(utility::move(value));
        }

        /**
         * @brief 构造值并追加到末尾。
         * @param args 值构造参数
         * @return 新元素引用
         */
        template <typename... Args>
        reference emplace_back(Args &&...args) {
            value_type value(utility::forward<Args>(args)...);
            return append(utility::move(value));
        }

        /**
         * @brief 查询已经发布的索引。
         * @param index 元素索引
         * @return 元素指针；未发布时返回空指针
         */
        value_type *try_get(size_type index) noexcept {
            if (index >= size()) {
                return nullptr;
            }
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            while (current && index < current->start) {
                current = current->previous;
            }
            return current && index < current->capacity ? current->values + index - current->start : nullptr;
        }

        /**
         * @brief 查询已经发布的索引。
         * @param index 元素索引
         * @return 元素指针；未发布时返回空指针
         */
        const value_type *try_get(size_type index) const noexcept {
            if (index >= size()) {
                return nullptr;
            }
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            while (current && index < current->start) {
                current = current->previous;
            }
            return current && index < current->capacity ? current->values + index - current->start : nullptr;
        }

        /**
         * @brief 获取已发布的元素。
         * @param index 元素索引
         * @return 元素引用
         */
        reference at(size_type index) {
            if (auto *element = try_get(index)) {
                return *element;
            }
            core::exceptions::logic::throw_out_of_range("atomic_grow_array::at: index out of range");
        }

        /**
         * @brief 获取已发布的元素。
         * @param index 元素索引
         * @return 元素引用
         */
        const_reference at(size_type index) const {
            if (auto *element = try_get(index)) {
                return *element;
            }
            core::exceptions::logic::throw_out_of_range("atomic_grow_array::at: index out of range");
        }

        /**
         * @brief 获取首元素。
         * @return 首元素引用
         */
        reference front() {
            return at(0);
        }

        /**
         * @brief 获取首元素。
         * @return 首元素引用
         */
        const_reference front() const {
            return at(0);
        }

        /**
         * @brief 获取末元素。
         * @return 末元素引用
         */
        reference back() {
            const auto current_size = size();
            if (current_size == 0) {
                core::exceptions::logic::throw_out_of_range("atomic_grow_array::back: empty array");
            }
            return at(current_size - 1);
        }

        /**
         * @brief 获取末元素。
         * @return 末元素引用
         */
        const_reference back() const {
            const auto current_size = size();
            if (current_size == 0) {
                core::exceptions::logic::throw_out_of_range("atomic_grow_array::back: empty array");
            }
            return at(current_size - 1);
        }

    private:
        template <typename Value>
        reference append(Value &&value) {
            size_type observed = size_.load(core::concurrency::memory_order_acquire);
            for (;;) {
                if (observed >= max_size()) {
                    core::exceptions::logic::throw_length_error("atomic_grow_array: size exceeded");
                }
                reserve(observed + 1);
                if (size_.compare_exchange_weak(observed, observed + 1, core::concurrency::memory_order_acq_rel,
                                                core::concurrency::memory_order_acquire)) {
                    auto *current = head_.load(core::concurrency::memory_order_acquire);
                    while (observed < current->start) {
                        current = current->previous;
                    }
                    auto &slot = current->values[observed - current->start];
                    slot = utility::forward<Value>(value);
                    return slot;
                }
            }
        }

        struct block {
            block *previous;
            size_type start;
            size_type capacity;
            value_type *values;
        };

        block *grow(size_type index) {
            if (index == static_cast<size_type>(-1)) {
                core::exceptions::logic::throw_length_error("atomic_grow_array: index exceeds capacity");
            }
            foundation::concurrency::unique_lock lock(growth_mutex_);
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            if (current && index < current->capacity) {
                return current;
            }
            const size_type start = current ? current->capacity : 0;
            size_type next = start ? start * 2 : 1;
            if (next <= index || next < start) {
                next = index + 1;
            }
            auto *values = new value_type[next - start]{};
            block *created;
            try {
                created = new block{current, start, next, values};
            } catch (...) {
                delete[] values;
                throw;
            }
            head_.store(created, core::concurrency::memory_order_release);
            return created;
        }

        core::concurrency::atomic<block *> head_{nullptr};
        core::concurrency::atomic<size_type> size_{0};
        foundation::concurrency::mutex growth_mutex_;
    };
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::atomic_grow_array;
}

#endif
