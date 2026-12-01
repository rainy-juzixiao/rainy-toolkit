#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_ATOMIC_GROW_ARRAY_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_ATOMIC_GROW_ARRAY_HPP

#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/core/memory/hazard_pointer.hpp>
#include <rainy/core/utility/move_iterator.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>

namespace rainy::foundation::collections::implements {
    /**
     * @brief 持有一个稳定地址的数组存储块。
     * @tparam Ty 元素类型
     */
    template <typename Ty>
    struct atomic_grow_array_block {
        atomic_grow_array_block *previous;
        decltype(sizeof(0)) start;
        decltype(sizeof(0)) capacity;
        Ty *values;

        ~atomic_grow_array_block() {
            delete[] values;
        }
    };

    /**
     * @brief 管理同一轮增长产生的存储块。
     * @tparam Ty 元素类型
     */
    template <typename Ty>
    struct atomic_grow_array_generation {
        using block = atomic_grow_array_block<Ty>;
        core::concurrency::atomic<block *> latest{nullptr};

        ~atomic_grow_array_generation() {
            auto *current = latest.load(core::concurrency::memory_order_acquire);
            while (current) {
                auto *previous = current->previous;
                delete current;
                current = previous;
            }
        }
    };
}

namespace rainy::foundation::collections::concurrency {
    /**
     * @brief 按需扩展的并发索引数组。
     * @tparam Ty 元素类型，要求可默认构造
     * @attention 元素地址在扩容后保持稳定；clear 会使裸引用和指针失效。调用方负责同步同一元素的读写。
     * 析构时不得有并发访问。
     */
    template <typename Ty>
    class atomic_grow_array {
    private:
        using block = implements::atomic_grow_array_block<Ty>;
        using generation = implements::atomic_grow_array_generation<Ty>;

    public:
        using value_type = Ty;
        using size_type = decltype(sizeof(0));
        using reference = value_type &;
        using const_reference = const value_type &;
        using pointer = value_type *;
        using const_pointer = const value_type *;

        /**
         * @brief 持有存储块保护的元素读取句柄。
         */
        class guarded_pointer {
        public:
            guarded_pointer(core::memory::hazard_pointer protection, const_pointer value) noexcept :
                protection_(utility::move(protection)), value_(value) {
            }

            const_pointer get() const noexcept {
                return value_;
            }

            const_reference operator*() const noexcept {
                return *value_;
            }

            const_pointer operator->() const noexcept {
                return value_;
            }

            explicit operator bool() const noexcept {
                return value_ != nullptr;
            }

        private:
            core::memory::hazard_pointer protection_;
            const_pointer value_;
        };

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
            if (auto *current = head_.load(core::concurrency::memory_order_acquire)) {
                core::memory::hazard_pointer_domain<generation>::global().retire(current);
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
         * @attention 视图不复制元素值；并发修改元素时仍需调用方同步。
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
        size_type capacity() const {
            auto protection = core::memory::make_hazard_pointer();
            auto *group = protection.protect(head_);
            auto *current = group ? group->latest.load(core::concurrency::memory_order_acquire) : nullptr;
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
            if (count != 0) {
                grow(count - 1);
            }
        }

        /**
         * @brief 清空数组并延迟回收受保护的旧存储块。
         * @attention 原有引用和裸指针在调用后失效；受保护读取句柄可继续读取旧元素。
         */
        void clear() {
            foundation::concurrency::unique_lock publication_lock(publication_mutex_);
            foundation::concurrency::unique_lock growth_lock(growth_mutex_);
            auto *previous = head_.exchange(nullptr, core::concurrency::memory_order::seq_cst);
            size_.store(0, core::concurrency::memory_order_release);
            if (previous) {
                core::memory::hazard_pointer_domain<generation>::global().retire(previous);
            }
        }

        /**
         * @brief 返回索引对应的元素，必要时扩容。
         * @param index 元素索引
         * @return 稳定的元素引用
         */
        value_type &operator[](size_type index) {
            foundation::concurrency::unique_lock publication_lock(publication_mutex_);
            auto *group = head_.load(core::concurrency::memory_order_acquire);
            auto *current = group ? group->latest.load(core::concurrency::memory_order_acquire) : nullptr;
            if (!current || index >= current->capacity) {
                current = grow(index);
            }
            if (const size_type observed = size_.load(core::concurrency::memory_order_relaxed); observed <= index) {
                size_.store(index + 1, core::concurrency::memory_order_release);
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
         * @attention 元素写入完成后发布索引；并发修改该元素仍需调用方同步。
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
         * @brief 获取受保护的已发布元素。
         * @param index 元素索引
         * @return 可在并发清空后继续读取旧元素的句柄
         */
        guarded_pointer guarded_get(size_type index) const {
            auto protection = core::memory::make_hazard_pointer();
            auto *group = protection.protect(head_);
            auto *current = group ? group->latest.load(core::concurrency::memory_order_acquire) : nullptr;
            if (index >= size()) {
                return guarded_pointer(utility::move(protection), nullptr);
            }
            while (current && index < current->start) {
                current = current->previous;
            }
            const_pointer value = current && index < current->capacity ? current->values + index - current->start : nullptr;
            return guarded_pointer(utility::move(protection), value);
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
         * @attention 与 clear 并发时应改用 guarded_get。
         */
        value_type *try_get(size_type index) {
            if (index >= size()) {
                return nullptr;
            }
            return const_cast<value_type *>(guarded_get(index).get());
        }

        /**
         * @brief 查询已经发布的索引。
         * @param index 元素索引
         * @return 元素指针；未发布时返回空指针
         * @attention 与 clear 并发时应改用 guarded_get。
         */
        const value_type *try_get(size_type index) const {
            if (index >= size()) {
                return nullptr;
            }
            return guarded_get(index).get();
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
            foundation::concurrency::unique_lock publication_lock(publication_mutex_);
            const size_type index = size_.load(core::concurrency::memory_order_relaxed);
            if (index >= max_size()) {
                core::exceptions::logic::throw_length_error("atomic_grow_array: size exceeded");
            }
            reserve(index + 1);
            auto *group = head_.load(core::concurrency::memory_order_acquire);
            auto *current = group->latest.load(core::concurrency::memory_order_acquire);
            while (index < current->start) {
                current = current->previous;
            }
            auto &slot = current->values[index - current->start];
            slot = utility::forward<Value>(value);
            size_.store(index + 1, core::concurrency::memory_order_release);
            return slot;
        }

        block *grow(size_type index) {
            if (index == static_cast<size_type>(-1)) {
                core::exceptions::logic::throw_length_error("atomic_grow_array: index exceeds capacity");
            }
            foundation::concurrency::unique_lock lock(growth_mutex_);
            auto *group = head_.load(core::concurrency::memory_order_acquire);
            auto *current = group ? group->latest.load(core::concurrency::memory_order_acquire) : nullptr;
            if (current && index < current->capacity) {
                return current;
            }
            const size_type start = current ? current->capacity : 0;
            size_type next = start ? start * 2 : 1;
            if (next <= index || next < start) {
                next = index + 1;
            }
            auto *fresh = group ? nullptr : new generation;
            try {
                auto *values = new value_type[next - start]{};
                block *created;
                try {
                    created = new block{current, start, next, values};
                } catch (...) {
                    delete[] values;
                    throw;
                }
                if (fresh) {
                    fresh->latest.store(created, core::concurrency::memory_order_relaxed);
                    head_.store(fresh, core::concurrency::memory_order_release);
                } else {
                    group->latest.store(created, core::concurrency::memory_order_release);
                }
                return created;
            } catch (...) {
                delete fresh;
                throw;
            }
        }

        core::concurrency::atomic<generation *> head_{nullptr};
        core::concurrency::atomic<size_type> size_{0};
        foundation::concurrency::mutex growth_mutex_;
        foundation::concurrency::mutex publication_mutex_;
    };
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::atomic_grow_array;
}

#endif
