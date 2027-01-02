#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_UNORDERED_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_UNORDERED_MAP_HPP

#include <type_traits>

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/foundation/collections/concurrency/implements/hazard_snapshot.hpp>
#include <rainy/foundation/collections/unordered_map.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>

namespace rainy::foundation::collections::implements {
    /**
     * @brief 鎸夐敭鍒嗘鍔犻攣鐨勫苟鍙戞槧灏勩€?     * @tparam Multi 鏄惁鍏佽閲嶅閿?     * @tparam Key 閿被鍨?     * @tparam Mapped 鍊肩被鍨?     * @tparam Hash 鍝堝笇鍑芥暟
     * @tparam KeyEqual 閿浉绛夋瘮杈冨櫒
     * @tparam Allocator 鍒嗛厤鍣?     * @attention 鏌ヨ閫氳繃杈撳嚭鍙傛暟澶嶅埗鍊硷紱瀹瑰櫒涓嶅悜閿佸鏆撮湶鍏冪礌寮曠敤銆傛瀽鏋勬椂涓嶅緱鏈夊苟鍙戣闂€?     */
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
         * @brief 鍦ㄦ寔閿佽鍥惧唴閬嶅巻鎵€鏈夊垎娈电殑鍙杩唬鍣ㄣ€?         */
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
         * @brief 鎸佹湁鎵€鏈夊垎娈甸攣鐨勫彧璇婚亶鍘嗚鍥俱€?         * @attention 杩唬鍣ㄤ笉寰楀湪瑙嗗浘鏋愭瀯鍚庝娇鐢紱鎸佹湁瑙嗗浘鏃朵笉寰楀啀娆¤皟鐢ㄤ細閿佸畾鍒嗘鐨勬垚鍛樺嚱鏁般€?         */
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
         * @brief 鏋勯€犺嚦灏戝叿鏈夋寚瀹氭€绘《鏁扮殑绌烘槧灏勩€?         * @param count 鐩爣鎬绘《鏁?         */
        explicit basic_concurrent_unordered_map(size_type count) {
            rehash(count);
        }

        /**
         * @brief 浠庤凯浠ｅ櫒鍖洪棿鏋勯€犳槧灏勩€?         * @param first 璧峰杩唬鍣?         * @param last 缁撴潫杩唬鍣?         * @param count 鐩爣鎬绘《鏁?         */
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
         * @brief 鑾峰彇鎸佹湁鎵€鏈夊垎娈甸攣鐨勫彧璇婚亶鍘嗚鍥俱€?         */
        read_guard read() const {
            return read_guard(*this);
        }

        /**
         * @brief 鎻掑叆涓嶅瓨鍦ㄧ殑閿€?         * @param key 閿?         * @param args 鍊兼瀯閫犲弬鏁?         * @return 鎻掑叆鎴愬姛鏃惰繑鍥?true
         */
        template <typename... Args, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool try_emplace(const key_type &key, Args &&...args)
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
         * @brief 鎻掑叆涓€涓敭鍊煎銆?         * @param value 閿€煎
         * @return 鎻掑叆鎴愬姛鏃惰繑鍥?true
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
         * @brief 绉诲姩鎻掑叆涓€涓敭鍊煎銆?         * @param value 閿€煎
         * @return 鎻掑叆鎴愬姛鏃惰繑鍥?true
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
         * @brief 鎻掑叆浠庢槧灏勪腑鎻愬彇鐨勮妭鐐广€?         * @param node 寰呮彃鍏ヨ妭鐐癸紱鍞竴閿啿绐佹椂淇濈暀璇ヨ妭鐐?         * @return 鎻掑叆鎴愬姛鏃惰繑鍥?true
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
         * @brief 鎻掑叆杩唬鍣ㄥ尯闂翠腑鐨勯敭鍊煎銆?         * @param first 璧峰杩唬鍣?         * @param last 缁撴潫杩唬鍣?         */
        template <typename Iter>
        void insert(Iter first, Iter last) {
            for (; first != last; ++first) {
                insert(*first);
            }
        }

        /**
         * @brief 鎻掑叆鑼冨洿涓殑閿€煎銆?         * @param range 杈撳叆鑼冨洿
         */
        template <typename Range>
        void insert_range(Range &&range) {
            for (auto &&value: range) {
                insert(value);
            }
        }

        /**
         * @brief 鎻掑叆涓€涓敭鍊煎銆?         * @param key 閿?         * @param value 鍊?         * @return 鎻掑叆鎴愬姛鏃惰繑鍥?true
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
         * @brief 鎻掑叆鎴栨浛鎹㈤敭瀵瑰簲鐨勫€笺€?         * @param key 閿?         * @param value 鏂板€?         * @return 鎻掑叆鏂伴敭鏃惰繑鍥?true
         */
        template <typename Value, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool insert_or_assign(const key_type &key, Value &&value)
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
         * @brief 浠呭湪閿笉瀛樺湪鏃舵彃鍏ュ€笺€?         * @param key 閿?         * @param value 鍊?         * @return 鎻掑叆鎴愬姛鏃惰繑鍥?true
         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool put_if_absent(const key_type &key, const mapped_type &value)
        {
            return try_emplace(key, value);
        }

        /**
         * @brief 浠呭湪閿搴旀寚瀹氬€兼椂鍒犻櫎銆?         * @param key 閿?         * @param expected 棰勬湡鍊?         * @return 鍒犻櫎鎴愬姛鏃惰繑鍥?true
         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool erase_if_equal(const key_type &key, const mapped_type &expected)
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
         * @brief 浠呭湪閿搴旈鏈熷€兼椂鏇挎崲銆?         * @param key 閿?         * @param expected 棰勬湡鍊?         * @param replacement 鏂板€?         * @return 鏇挎崲鎴愬姛鏃惰繑鍥?true
         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool replace_if_equal(const key_type &key, const mapped_type &expected, const mapped_type &replacement)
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
         * @brief 浠呭湪閿瓨鍦ㄦ椂鏇挎崲鍏跺€笺€?         * @param key 閿?         * @param replacement 鏂板€?         * @return 鏇挎崲鎴愬姛鏃惰繑鍥?true
         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool replace(const key_type &key, const mapped_type &replacement)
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
         * @brief 鍦ㄩ敭涓嶅瓨鍦ㄦ椂璁＄畻骞舵彃鍏ュ€笺€?         * @param key 閿?         * @param fn 鎺ユ敹閿苟杩斿洖鏂板€肩殑鍑芥暟
         * @return 閿搴旂殑鍊煎壇鏈?         * @attention 鍥炶皟鎵ц鏃舵寔鏈夎閿墍鍦ㄥ垎娈电殑閿侊紝涓嶅緱鍐嶆璁块棶姝ゅ垎娈点€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type compute_if_absent(const key_type &key, Fn &&fn)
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
         * @brief 鍦ㄩ敭瀛樺湪鏃惰绠楀苟淇濆瓨鏂板€笺€?         * @param key 閿?         * @param fn 鎺ユ敹鐜版湁鍊煎苟杩斿洖鏂板€肩殑鍑芥暟
         * @return 閿瓨鍦ㄦ椂杩斿洖 true
         * @attention 鍥炶皟鎵ц鏃舵寔鏈夎閿墍鍦ㄥ垎娈电殑閿侊紝涓嶅緱鍐嶆璁块棶姝ゅ垎娈点€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        bool compute_if_present(const key_type &key, Fn &&fn)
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
         * @brief 鏍规嵁閿笌鐜版湁鍊艰绠楀苟淇濆瓨鏂板€笺€?         * @param key 閿?         * @param fn 鎺ユ敹閿笌鐜版湁鍊兼寚閽堝苟杩斿洖鏂板€肩殑鍑芥暟锛涢敭涓嶅瓨鍦ㄦ椂鎸囬拡涓虹┖
         * @return 鏂板€煎壇鏈?         * @attention 鍥炶皟鎵ц鏃舵寔鏈夎閿墍鍦ㄥ垎娈电殑閿侊紝涓嶅緱鍐嶆璁块棶姝ゅ垎娈点€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type compute(const key_type &key, Fn &&fn)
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
         * @brief 鎸夐敭鍘熷瓙褰掑苟涓€涓€笺€?         * @param key 閿?         * @param value 寰呭綊骞跺€?         * @param fn 鎺ユ敹鐜版湁鍊煎拰寰呭綊骞跺€煎苟杩斿洖鏂板€肩殑鍑芥暟
         * @return 褰掑苟鍚庣殑鍊煎壇鏈?         * @attention 鍥炶皟鎵ц鏃舵寔鏈夎閿墍鍦ㄥ垎娈电殑閿侊紝涓嶅緱鍐嶆璁块棶姝ゅ垎娈点€?         */
        template <typename Fn, bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type merge_value(const key_type &key, const mapped_type &value, Fn &&fn)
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
         * @brief 灏嗘寚瀹氶敭鐨勫€煎鍒跺埌杈撳嚭鍙傛暟銆?         * @param key 閿?         * @param output 鎺ユ敹鍊肩殑瀵硅薄
         * @return 鎵惧埌閿椂杩斿洖 true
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
         * @brief 灏嗘寚瀹氶敭鐨勫€煎鍒跺埌杈撳嚭鍙傛暟銆?         * @param key 閿?         * @param output 鎺ユ敹鍊肩殑瀵硅薄
         * @return 鎵惧埌閿椂杩斿洖 true
         */
        bool find(const key_type &key, mapped_type &output) const {
            return find_copy(key, output);
        }

        /**
         * @brief 杩斿洖鎸囧畾閿殑鍊煎壇鏈紝閿笉瀛樺湪鏃惰繑鍥為粯璁ゅ€笺€?         * @param key 閿?         * @param fallback 榛樿鍊?         */
        mapped_type get_or_default(const key_type &key, const mapped_type &fallback) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            auto it = part.values.find(key);
            return it == part.values.end() ? fallback : it->second;
        }

        /**
         * @brief 澶嶅埗鍏锋湁鎸囧畾閿殑鎵€鏈夊€笺€?         * @param key 閿?         * @return 鍊煎壇鏈泦鍚?         */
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
         * @brief 鑾峰彇鎸囧畾閿殑鍊煎壇鏈€?         * @param key 閿?         * @return 鍊煎壇鏈?         */
        template <bool Enabled = !Multi, std::enable_if_t<Enabled, int> = 0>
        mapped_type at(const key_type &key) const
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
         * @brief 鍦ㄩ攣淇濇姢涓嬭闂寚瀹氶敭鐨勫€笺€?         * @param key 閿?         * @param fn 鎺ユ敹鍊煎紩鐢ㄧ殑鍑芥暟
         * @return 閿瓨鍦ㄦ椂杩斿洖 true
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
         * @brief 鍦ㄩ攣淇濇姢涓嬪彧璇昏闂寚瀹氶敭鐨勫€笺€?         * @param key 閿?         * @param fn 鎺ユ敹甯搁噺鍊煎紩鐢ㄧ殑鍑芥暟
         * @return 閿瓨鍦ㄦ椂杩斿洖 true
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
         * @brief 妫€鏌ラ敭鏄惁瀛樺湪銆?         * @param key 閿?         */
        bool contains(const key_type &key) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            return part.values.contains(key);
        }

        /**
         * @brief 杩斿洖閿殑鍑虹幇娆℃暟銆?         * @param key 閿?         * @return 閿瓨鍦ㄦ椂涓轰竴锛屽惁鍒欎负闆?         */
        size_type count(const key_type &key) const {
            auto &part = stripe_for(key);
            foundation::concurrency::unique_lock lock(part.mutex);
            return part.values.count(key);
        }

        /**
         * @brief 鍒犻櫎閿€?         * @param key 閿?         * @return 鍒犻櫎鎴愬姛鏃惰繑鍥?true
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
         * @brief 鎻愬彇鎸囧畾閿搴旂殑涓€涓妭鐐广€?         * @param key 閿?         * @return 鎻愬彇鐨勮妭鐐癸紱閿笉瀛樺湪鏃朵负绌?         */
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
         * @brief 灏嗗彟涓€鏄犲皠涓彲鎻掑叆鐨勮妭鐐硅浆绉诲埌褰撳墠鏄犲皠銆?         * @param other 婧愭槧灏?         * @attention 杞Щ鏈熼棿鍚屾椂閿佸畾涓や釜鏄犲皠鐨勬墍鏈夊垎娈点€?         */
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
         * @brief 鍒犻櫎鎵€鏈夊厓绱犮€備笌鍏朵粬骞跺彂鎿嶄綔閫愭鍚屾銆?         */
        void clear() {
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                const size_type removed = part.values.size();
                part.values.clear();
                size_.fetch_sub(removed, core::concurrency::memory_order_relaxed);
            }
        }

        /**
         * @brief 鍒犻櫎婊¤冻璋撹瘝鐨勫厓绱犮€?         * @param pred 鎺ユ敹閿€煎鐨勮皳璇?         * @return 鍒犻櫎鐨勫厓绱犳暟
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
         * @brief 澶嶅埗鍚勫垎娈电殑閿€煎浠ヤ緵閬嶅巻銆?         * @return 閿€煎鍓湰闆嗗悎
         * @attention 鍚勫垎娈典緷娆″鍒讹紝瀛樺湪骞跺彂淇敼鏃跺苟闈炲叏灞€鍚屼竴鏃跺埢鐨勫揩鐓с€?         */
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
         * @brief 杩斿洖鍙劚绂诲垎娈甸攣閬嶅巻鐨勫彈淇濇姢蹇収銆?         * @return 鍦ㄨ鍥惧瓨娲绘湡闂翠笉浼氳鍥炴敹鐨勯敭鍊煎鍓湰
         */
        protected_snapshot_guard protected_snapshot() const {
            return snapshots_.publish(snapshot());
        }

        /**
         * @brief 渚濇璁块棶澶嶅埗寰楀埌鐨勯敭鍊煎銆?         * @param fn 鎺ユ敹閿€煎鐨勫嚱鏁?         * @attention 鍒嗘涔嬮棿鐨勫鍒朵笉鏄叏灞€鍚屼竴鏃跺埢鐨勫揩鐓с€?         */
        template <typename Fn>
        void for_each(Fn &&fn) const {
            auto values = snapshot();
            for (const auto &value: values) {
                fn(value);
            }
        }

        /**
         * @brief 杩斿洖褰撳墠鍏冪礌鏁般€?         */
        size_type size() const noexcept {
            return size_.load(core::concurrency::memory_order_acquire);
        }

        /**
         * @brief 杩斿洖瀹瑰櫒鍙〃绀虹殑鏈€澶у厓绱犳暟銆?         */
        static constexpr size_type max_size() noexcept {
            return static_cast<size_type>(-1);
        }

        /**
         * @brief 杩斿洖鍝堝笇鍑芥暟鍓湰銆?         */
        hasher hash_function() const {
            return hasher_;
        }

        /**
         * @brief 杩斿洖閿浉绛夋瘮杈冨櫒鍓湰銆?         */
        key_equal key_eq() const {
            return key_equal_;
        }

        /**
         * @brief 杩斿洖鍒嗛厤鍣ㄥ壇鏈€?         */
        allocator_type get_allocator() const {
            foundation::concurrency::unique_lock lock(stripes_[0].mutex);
            return stripes_[0].values.get_allocator();
        }

        /**
         * @brief 杩斿洖鍚勫垎娈靛簳灞傛《鏁伴噺涔嬪拰銆?         */
        size_type bucket_count() const {
            size_type result = 0;
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                result += part.values.bucket_count();
            }
            return result;
        }

        /**
         * @brief 杩斿洖鍙〃绀虹殑鏈€澶ф《鏁伴噺銆?         */
        static constexpr size_type max_bucket_count() noexcept {
            return static_cast<size_type>(-1);
        }

        /**
         * @brief 杩斿洖鎸囧畾閿綋鍓嶆墍鍦ㄧ殑鍏ㄥ眬妗剁紪鍙枫€?         * @param key 閿?         * @attention 鍏朵粬绾跨▼閲嶆柊鍝堝笇鍚庯紝妗剁紪鍙峰彲鑳芥敼鍙樸€?         */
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
         * @brief 杩斿洖褰撳墠鍏ㄥ眬妗朵腑鐨勫厓绱犳暟閲忋€?         * @param index 妗剁紪鍙?         * @attention 鍏朵粬绾跨▼閲嶆柊鍝堝笇鍚庯紝妗剁紪鍙峰彲鑳芥敼鍙樸€?         */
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
         * @brief 杩斿洖褰撳墠鍏冪礌鏁颁笌妗舵暟涔嬫瘮銆?         */
        float load_factor() const {
            const size_type buckets = bucket_count();
            return buckets ? static_cast<float>(size()) / static_cast<float>(buckets) : 0.0f;
        }

        /**
         * @brief 杩斿洖姣忎釜鍒嗘鐨勬渶澶ц杞藉洜瀛愩€?         */
        float max_load_factor() const {
            foundation::concurrency::unique_lock lock(stripes_[0].mutex);
            return stripes_[0].values.max_load_factor();
        }

        /**
         * @brief 璁剧疆姣忎釜鍒嗘鐨勬渶澶ц杞藉洜瀛愩€?         * @param value 鏂扮殑鏈€澶ц杞藉洜瀛?         */
        void max_load_factor(float value) {
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                part.values.max_load_factor(value);
            }
        }

        /**
         * @brief 涓烘墍鏈夊垎娈甸鐣欐€昏鑷冲皯 count 涓厓绱犵殑瀹归噺銆?         * @param count 棰勬湡鍏冪礌鏁?         */
        void reserve(size_type count) {
            const size_type per_stripe = count / stripe_count + (count % stripe_count != 0);
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                part.values.reserve(per_stripe);
            }
        }

        /**
         * @brief 璋冩暣鍚勫垎娈靛簳灞傛《鏁伴噺銆?         * @param count 鐩爣鎬绘《鏁?         */
        void rehash(size_type count) {
            const size_type per_stripe = count / stripe_count + (count % stripe_count != 0);
            for (auto &part: stripes_) {
                foundation::concurrency::unique_lock lock(part.mutex);
                part.values.rehash(per_stripe);
            }
        }

        /**
         * @brief 妫€鏌ユ槧灏勬槸鍚︿负绌恒€?         */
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
     * @brief 鎸夐敭鍒嗘鍔犻攣涓旈敭鍞竴鐨勬棤搴忔槧灏勩€?     * @tparam Key 閿被鍨?     * @tparam Mapped 鍊肩被鍨?     * @tparam Hash 鍝堝笇鍑芥暟
     * @tparam KeyEqual 閿浉绛夋瘮杈冨櫒
     * @tparam Allocator 鍒嗛厤鍣?     */
    template <typename Key, typename Mapped, typename Hash = utility::hash<Key>, typename KeyEqual = functional::equal<Key>,
              typename Allocator = core::memory::allocator<core::container::pair<const Key, Mapped>>>
    class concurrent_unordered_map : public implements::basic_concurrent_unordered_map<false, Key, Mapped, Hash, KeyEqual, Allocator> {
    public:
        using base = implements::basic_concurrent_unordered_map<false, Key, Mapped, Hash, KeyEqual, Allocator>;
        using base::base;
    };

    /**
     * @brief 鎸夐敭鍒嗘鍔犻攣涓斿厑璁搁噸澶嶉敭鐨勬棤搴忔槧灏勩€?     * @tparam Key 閿被鍨?     * @tparam Mapped 鍊肩被鍨?     * @tparam Hash 鍝堝笇鍑芥暟
     * @tparam KeyEqual 閿浉绛夋瘮杈冨櫒
     * @tparam Allocator 鍒嗛厤鍣?     */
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
