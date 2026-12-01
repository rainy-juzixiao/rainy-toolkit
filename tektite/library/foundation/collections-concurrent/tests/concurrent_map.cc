#include <catch2/catch_test_macros.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/foundation/collections/concurrency/concurrent_map.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

using rainy::foundation::collections::concurrency::concurrent_map;
using rainy::foundation::collections::concurrency::concurrent_multimap;

TEST_CASE("concurrent_map keeps keys ordered and supports bounds", "[concurrent_map]") {
    concurrent_map<int, int> values;
    REQUIRE(values.try_emplace(5, 50));
    REQUIRE(values.try_emplace(1, 10));
    REQUIRE(values.try_emplace(3, 30));

    auto copy = values.snapshot();
    REQUIRE(copy.size() == 3);
    REQUIRE(copy[0].first == 1);
    REQUIRE(copy[1].first == 3);
    REQUIRE(copy[2].first == 5);

    int key = 0;
    int mapped = 0;
    REQUIRE(values.lower_bound_copy(2, key, mapped));
    REQUIRE(key == 3);
    REQUIRE(mapped == 30);
    REQUIRE(values.upper_bound_copy(3, key, mapped));
    REQUIRE(key == 5);
    REQUIRE_FALSE(values.lower_bound_copy(6, key, mapped));

    {
        auto guard = values.read();
        REQUIRE(guard->lower_bound(2)->first == 3);
        REQUIRE(guard->upper_bound(3)->first == 5);
        auto it = guard.end();
        --it;
        REQUIRE(it->first == 5);
    }

    auto held = values.protected_snapshot();
    rainy::foundation::concurrency::thread writer(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        values.clear();
        for (int i = 0; i < 150; ++i) {
            values.try_emplace(i, i);
            auto current = values.protected_snapshot();
            rainy::core::memory::hazard_pointer_domain<concurrent_map<int, int>::snapshot_type>::global().reclaim();
        }
    });
    writer.join();
    REQUIRE(held.size() == 3);
    REQUIRE(held.begin()->first == 1);
    REQUIRE(values.size() == 150);
}

TEST_CASE("concurrent_multimap preserves duplicate keys in order", "[concurrent_map][concurrent_multimap]") {
    concurrent_multimap<int, int> values;
    REQUIRE(values.emplace(3, 30));
    REQUIRE(values.emplace(1, 10));
    REQUIRE(values.emplace(3, 31));
    REQUIRE(values.count(3) == 2);
    auto copy = values.snapshot();
    REQUIRE(copy.size() == 3);
    REQUIRE(copy[0].first == 1);
    REQUIRE(copy[1].first == 3);
    REQUIRE(copy[2].first == 3);
    REQUIRE(values.equal_range_copy(3).size() == 2);
    REQUIRE(values.erase(3) == 2);
    REQUIRE(values.size() == 1);
}

namespace {
    struct descending_compare {
        bool operator()(int left, int right) const noexcept {
            return left > right;
        }
    };
}

TEST_CASE("concurrent_map uses its ordering comparator", "[concurrent_map]") {
    concurrent_map<int, int, descending_compare> values;
    values.emplace(1, 10);
    values.emplace(3, 30);
    values.emplace(2, 20);
    auto copy = values.snapshot();
    REQUIRE(copy[0].first == 3);
    REQUIRE(copy[1].first == 2);
    REQUIRE(copy[2].first == 1);
}

TEST_CASE("concurrent_map preserves node transfer and conditional updates", "[concurrent_map]") {
    concurrent_map<int, int> source;
    concurrent_map<int, int> target;
    REQUIRE(source.put_if_absent(4, 40));
    REQUIRE_FALSE(source.put_if_absent(4, 41));
    REQUIRE(source.compute_if_absent(2, [](int key) { return key * 10; }) == 20);
    REQUIRE(source.compute_if_present(2, [](int value) { return value + 1; }));
    REQUIRE(source.compute(2, [](int, const int *current) { return *current + 1; }) == 22);
    REQUIRE(source.merge_value(2, 3, [](int left, int right) { return left + right; }) == 25);
    REQUIRE_FALSE(source.replace_if_equal(2, 22, 30));
    REQUIRE(source.replace_if_equal(2, 25, 30));
    REQUIRE(source.replace(2, 32));
    REQUIRE(source.erase_if_equal(2, 32));

    auto node = source.extract(4);
    REQUIRE_FALSE(node.empty());
    REQUIRE(target.insert(node));
    REQUIRE(node.empty());
    source.emplace(1, 10);
    target.merge(source);
    REQUIRE(source.empty());
    REQUIRE(target.snapshot()[0].first == 1);
    REQUIRE(target.snapshot()[1].first == 4);
    target.swap(source);
    REQUIRE(target.empty());
    REQUIRE(source.size() == 2);
}

TEST_CASE("concurrent_map basic operations", "[concurrent_map]") {
    concurrent_map<int, int> values;
    REQUIRE(values.empty());
    REQUIRE(values.try_emplace(1, 10));
    REQUIRE_FALSE(values.try_emplace(1, 20));
    int output = 0;
    REQUIRE(values.find_copy(1, output));
    REQUIRE(output == 10);
    REQUIRE_FALSE(values.insert_or_assign(1, 30));
    REQUIRE(values.find_copy(1, output));
    REQUIRE(output == 30);
    REQUIRE(values.erase(1));
    REQUIRE_FALSE(values.contains(1));
    REQUIRE(values.empty());
    REQUIRE(values.count(1) == 0);
    REQUIRE(values.emplace(2, 40));
    REQUIRE(values.count(2) == 1);
    REQUIRE(values.at(2) == 40);
    REQUIRE(values.with_value(2, [](int &value) { value = 41; }));
    REQUIRE(values.at(2) == 41);
    REQUIRE_THROWS(values.at(3));
    REQUIRE(values.snapshot().size() == 1);
    REQUIRE(values.erase_if([](const auto &entry) { return entry.first == 2; }) == 1);
    REQUIRE(values.empty());
    REQUIRE(values.insert_or_assign(2, 42));
    values.clear();
    REQUIRE(values.empty());
    rainy::core::container::pair<const int, int> entries[]{{3, 30}, {4, 40}};
    values.insert(entries, entries + 2);
    REQUIRE(values.size() == 2);
    REQUIRE(values.find(4, output));
    REQUIRE(output == 40);
}

TEST_CASE("concurrent_map inserts across threads", "[concurrent_map][concurrency]") {
    concurrent_map<int, int> values;
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&values, worker] {
            for (int i = 0; i < 100; ++i) {
                values.try_emplace(worker * 100 + i, worker);
            }
        });
    }
    threads.clear();
    REQUIRE(values.size() == 400);
    for (int worker = 0; worker < 4; ++worker) {
        for (int i = 0; i < 100; ++i) {
            int output = -1;
            REQUIRE(values.find_copy(worker * 100 + i, output));
            REQUIRE(output == worker);
        }
    }
}
