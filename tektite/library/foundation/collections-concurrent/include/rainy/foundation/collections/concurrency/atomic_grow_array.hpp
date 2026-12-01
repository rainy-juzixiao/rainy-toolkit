#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_ATOMIC_GROW_ARRAY_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_ATOMIC_GROW_ARRAY_HPP

#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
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
         * @brief 返回已分配的元素容量。
         */
        size_type capacity() const noexcept {
            auto *current = head_.load(core::concurrency::memory_order_acquire);
            return current ? current->capacity : 0;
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

    private:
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
