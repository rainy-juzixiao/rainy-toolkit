#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_IMPLEMENTS_HAZARD_SNAPSHOT_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_IMPLEMENTS_HAZARD_SNAPSHOT_HPP

#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/memory/hazard_pointer.hpp>

namespace rainy::foundation::collections::implements {
    /**
     * @brief 管理可被并发读取的不可变快照，并延迟回收已替换的快照。
     * @tparam Snapshot 快照类型
     */
    template <typename Snapshot>
    class hazard_snapshot_cache {
    public:
        class guard {
        public:
            guard(core::memory::hazard_pointer protection, const Snapshot *snapshot) noexcept :
                protection_(utility::move(protection)), snapshot_(snapshot) {
            }

            const Snapshot &operator*() const noexcept {
                return *snapshot_;
            }

            const Snapshot *operator->() const noexcept {
                return snapshot_;
            }

            auto begin() const {
                return snapshot_->begin();
            }

            auto end() const {
                return snapshot_->end();
            }

            auto size() const noexcept {
                return snapshot_->size();
            }

        private:
            core::memory::hazard_pointer protection_;
            const Snapshot *snapshot_;
        };

        hazard_snapshot_cache() = default;
        hazard_snapshot_cache(const hazard_snapshot_cache &) = delete;
        hazard_snapshot_cache &operator=(const hazard_snapshot_cache &) = delete;

        ~hazard_snapshot_cache() {
            if (auto *current = current_.load(core::concurrency::memory_order_acquire)) {
                core::memory::hazard_pointer_domain<Snapshot>::global().retire(current);
            }
        }

        /**
         * @brief 发布新快照并返回保护该快照的读取视图。
         * @param snapshot 新快照
         * @return 受保护的读取视图
         */
        guard publish(Snapshot snapshot) const {
            auto protection = core::memory::make_hazard_pointer();
            auto *next = new Snapshot(utility::move(snapshot));
            protection.protect(next);
            auto *previous = current_.exchange(next, core::concurrency::memory_order::seq_cst);
            if (previous) {
                core::memory::hazard_pointer_domain<Snapshot>::global().retire(previous);
            }
            return guard(utility::move(protection), next);
        }

    private:
        mutable core::concurrency::atomic<Snapshot *> current_{nullptr};
    };
}

#endif
