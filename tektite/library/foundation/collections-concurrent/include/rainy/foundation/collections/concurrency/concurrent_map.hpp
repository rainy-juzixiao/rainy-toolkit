#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP

#include <type_traits>

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/foundation/collections/concurrency/implements/hazard_snapshot.hpp>
#include <rainy/foundation/collections/map.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/concurrency/shared_mutex.hpp>

namespace rainy::foundation::collections::implements {
    /**
     * @brief 浣跨敤绾㈤粦鏍戝拰璇诲啓閿佺殑鏈夊簭骞跺彂鏄犲皠銆?     * @tparam Multi 鏄惁鍏佽閲嶅閿?     * @tparam Key 閿被鍨?     * @tparam Mapped 鏄犲皠鍊肩被鍨?     * @tparam Compare 閿瘮杈冨櫒
     * @tparam Allocator 鍒嗛厤鍣?     * @attention 杩唬鍣ㄥ彧鍦ㄥ搴旀寔閿佽鍥惧唴鏈夋晥锛屾瀽鏋勬椂涓嶅緱鏈夊苟鍙戣闂€?     */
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
         * @brief 鎸佹湁鍏变韩閿佺殑鏈夊簭鍙瑙嗗浘銆?         */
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
         * @brief 鎸佹湁鐙崰閿佺殑鏈夊簭鍙啓瑙嗗浘銆?         */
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
         * @brief 鑾峰彇鎸侀攣鐨勬湁搴忓彧璇昏鍥俱€?         */
        read_guard read() const {
            return read_guard(*this);
        }

        /**
         * @brief 鑾峰彇鎸侀攣鐨勬湁搴忓彲鍐欒鍥俱€?         */
        write_guard write() {
            return write_guard(*this);
        }

        /**
         * @brief 鎻掑叆涓嶅瓨鍦ㄧ殑閿€?         */
        template <typename... Args, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool try_emplace(const key_type &key, Args &&...args)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.try_emplace(key, utility::forward<Args>(args)...).second;
        }

        /**
         * @brief 鎻掑叆閿€煎銆?         */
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
         * @brief 鎻掑叆閿€煎銆?         */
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
         * @brief 鎻掑叆浠庢湁搴忔槧灏勬彁鍙栫殑鑺傜偣銆?         */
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
         * @brief 鎻掑叆杩唬鍣ㄥ尯闂淬€?         */
        template <typename Iter>
        void insert(Iter first, Iter last) {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.insert(first, last);
        }

        /**
         * @brief 鎻掑叆鑼冨洿涓殑閿€煎銆?         */
        template <typename Range>
        void insert_range(Range &&range) {
            foundation::concurrency::unique_lock lock(mutex_);
            for (auto &&value: range) {
                values_.insert(value);
            }
        }

        /**
         * @brief 鎻掑叆閿拰鍊笺€?         */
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
         * @brief 鎻掑叆鏂伴敭鎴栨浛鎹㈢幇鏈夊€笺€?         */
        template <typename Value, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool insert_or_assign(const key_type &key, Value &&value)
        {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.insert_or_assign(key, utility::forward<Value>(value)).second;
        }

        /**
         * @brief 鍙湪閿笉瀛樺湪鏃舵彃鍏ュ€笺€?         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool put_if_absent(const key_type &key, const mapped_type &value)
        {
            return try_emplace(key, value);
        }

        /**
         * @brief 鍙湪閿搴旈鏈熷€兼椂鍒犻櫎銆?         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool erase_if_equal(const key_type &key, const mapped_type &expected)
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
         * @brief 鍙湪閿搴旈鏈熷€兼椂鏇挎崲銆?         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool replace_if_equal(const key_type &key, const mapped_type &expected, const mapped_type &replacement)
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
         * @brief 鍙湪閿瓨鍦ㄦ椂鏇挎崲鍏跺€笺€?         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool replace(const key_type &key, const mapped_type &replacement)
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
         * @brief 鍦ㄩ敭涓嶅瓨鍦ㄦ椂璁＄畻骞舵彃鍏ュ€笺€?         * @attention 鍥炶皟鏈熼棿鎸佹湁鐙崰閿侊紝涓嶅緱閲嶅叆璇ユ槧灏勩€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type compute_if_absent(const key_type &key, Fn &&fn)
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
         * @brief 鍦ㄩ敭瀛樺湪鏃惰绠楀苟淇濆瓨鏂板€笺€?         * @attention 鍥炶皟鏈熼棿鎸佹湁鐙崰閿侊紝涓嶅緱閲嶅叆璇ユ槧灏勩€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool compute_if_present(const key_type &key, Fn &&fn)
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
         * @brief 鏍规嵁閿笌鍘熷€艰绠楀苟淇濆瓨鏂板€笺€?         * @attention 鍥炶皟鏈熼棿鎸佹湁鐙崰閿侊紝涓嶅緱閲嶅叆璇ユ槧灏勩€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type compute(const key_type &key, Fn &&fn)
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
         * @brief 鎸夐敭鍘熷瓙褰掑苟涓€涓€笺€?         * @attention 鍥炶皟鏈熼棿鎸佹湁鐙崰閿侊紝涓嶅緱閲嶅叆璇ユ槧灏勩€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type merge_value(const key_type &key, const mapped_type &value, Fn &&fn)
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
         * @brief 灏嗘寚瀹氶敭鐨勫€煎鍒跺埌杈撳嚭鍙傛暟銆?         */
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
         * @brief 灏嗘寚瀹氶敭鐨勫€煎鍒跺埌杈撳嚭鍙傛暟銆?         */
        bool find(const key_type &key, mapped_type &output) const {
            return find_copy(key, output);
        }

        /**
         * @brief 杩斿洖鎸囧畾閿殑鍊兼垨榛樿鍊煎壇鏈€?         */
        mapped_type get_or_default(const key_type &key, const mapped_type &fallback) const {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.find(key);
            return it == values_.end() ? fallback : it->second;
        }

        /**
         * @brief 杩斿洖鎸囧畾閿殑鍊煎壇鏈€?         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type at(const key_type &key) const
        {
            foundation::concurrency::shared_lock lock(mutex_);
            auto it = values_.find(key);
            if (it == values_.end()) {
                core::exceptions::logic::throw_out_of_range("concurrent_map::at: key not found");
            }
            return it->second;
        }

        /**
         * @brief 鍦ㄧ嫭鍗犻攣涓闂寚瀹氶敭鐨勫€笺€?         */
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
         * @brief 鍦ㄥ叡浜攣涓彧璇昏闂寚瀹氶敭鐨勫€笺€?         */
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
         * @brief 妫€鏌ユ寚瀹氶敭鏄惁瀛樺湪銆?         */
        bool contains(const key_type &key) const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.contains(key);
        }

        /**
         * @brief 杩斿洖鎸囧畾閿殑鍑虹幇娆℃暟銆?         */
        size_type count(const key_type &key) const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.count(key);
        }

        /**
         * @brief 澶嶅埗鎸囧畾閿搴旂殑鎵€鏈夊€笺€?         */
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
         * @brief 澶嶅埗绗竴涓笉灏忎簬鎸囧畾閿殑鍏冪礌銆?         */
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
         * @brief 澶嶅埗绗竴涓ぇ浜庢寚瀹氶敭鐨勫厓绱犮€?         */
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
         * @brief 鍒犻櫎鎸囧畾閿殑鎵€鏈夊厓绱犮€?         */
        size_type erase(const key_type &key) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.erase(key);
        }

        /**
         * @brief 鎻愬彇鎸囧畾閿殑涓€涓妭鐐广€?         */
        node_type extract(const key_type &key) {
            foundation::concurrency::unique_lock lock(mutex_);
            return values_.extract(key);
        }

        /**
         * @brief 浠庡彟涓€鏄犲皠杞Щ鍙彃鍏ョ殑鑺傜偣銆?         */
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
         * @brief 涓庡彟涓€鏄犲皠浜ゆ崲鍏ㄩ儴鍏冪礌銆?         */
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
         * @brief 鍒犻櫎婊¤冻璋撹瘝鐨勫厓绱犮€?         */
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
         * @brief 娓呯┖鏄犲皠銆?         */
        void clear() {
            foundation::concurrency::unique_lock lock(mutex_);
            values_.clear();
        }

        /**
         * @brief 杩斿洖鎸夐敭鎺掑簭鐨勫厓绱犲壇鏈€?         */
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
         * @brief 杩斿洖鍙湪閿佸閬嶅巻鐨勫彈淇濇姢鏈夊簭蹇収銆?         */
        protected_snapshot_guard protected_snapshot() const {
            return snapshots_.publish(snapshot());
        }

        /**
         * @brief 渚濇璁块棶鎸夐敭鎺掑簭鐨勫厓绱犲壇鏈€?         */
        template <typename Fn>
        void for_each(Fn &&fn) const {
            auto values = snapshot();
            for (const auto &value: values) {
                fn(value);
            }
        }

        /**
         * @brief 杩斿洖褰撳墠鍏冪礌鏁般€?         */
        size_type size() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.size();
        }

        /**
         * @brief 妫€鏌ユ槧灏勬槸鍚︿负绌恒€?         */
        bool empty() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.empty();
        }

        /**
         * @brief 杩斿洖鍙绾崇殑鏈€澶у厓绱犳暟銆?         */
        size_type max_size() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.max_size();
        }

        /**
         * @brief 杩斿洖閿瘮杈冨櫒鍓湰銆?         */
        key_compare key_comp() const {
            foundation::concurrency::shared_lock lock(mutex_);
            return values_.key_comp();
        }

        /**
         * @brief 杩斿洖鍒嗛厤鍣ㄥ壇鏈€?         */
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
     * @brief 閿湁搴忎笖鍞竴鐨勫苟鍙戞槧灏勩€?     */
    template <typename Key, typename Mapped, typename Compare = functional::less<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class concurrent_map : public implements::basic_concurrent_ordered_map<false, Key, Mapped, Compare, Allocator> {
    public:
        using base = implements::basic_concurrent_ordered_map<false, Key, Mapped, Compare, Allocator>;
        using base::base;
    };

    /**
     * @brief 閿湁搴忎笖鍏佽閲嶅閿殑骞跺彂鏄犲皠銆?     */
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
