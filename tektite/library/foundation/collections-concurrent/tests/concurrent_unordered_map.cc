#include <catch2/catch_test_macros.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/foundation/collections/concurrency/concurrent_unordered_map.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

using rainy::foundation::collections::concurrency::concurrent_unordered_map;
using rainy::foundation::collections::concurrency::concurrent_unordered_multimap;

TEST_CASE("concurrent unordered maps protect snapshots during replacement", "[concurrent_unordered_map][concurrency]") {
    concurrent_unordered_map<int, int> unique;
    unique.emplace(1, 10);
    auto held = unique.protected_snapshot();
    rainy::foundation::concurrency::thread writer(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        unique.clear();
        unique.emplace(2, 20);
        for (int i = 0; i < 150; ++i) {
            auto latest = unique.protected_snapshot();
            rainy::core::memory::hazard_pointer_domain<concurrent_unordered_map<int, int>::snapshot_type>::global().reclaim();
        }
    });
    writer.join();
    REQUIRE(held.size() == 1);
    REQUIRE(held.begin()->first == 1);
    REQUIRE(held.begin()->second == 10);
    REQUIRE(unique.contains(2));

    concurrent_unordered_multimap<int, int> multi;
    multi.emplace(3, 30);
    multi.emplace(3, 31);
    auto old_multi = multi.protected_snapshot();
    multi.erase(3);
    auto empty_multi = multi.protected_snapshot();
    REQUIRE(empty_multi.size() == 0);
    REQUIRE(old_multi.size() == 2);
}

TEST_CASE("concurrent unordered map protected snapshot outlives its owner", "[concurrent_unordered_map]") {
    auto held = [] {
        concurrent_unordered_map<int, int> values;
        values.emplace(7, 70);
        return values.protected_snapshot();
    }();
    rainy::core::memory::hazard_pointer_domain<concurrent_unordered_map<int, int>::snapshot_type>::global().reclaim();
    REQUIRE(held.size() == 1);
    REQUIRE(held.begin()->first == 7);
    REQUIRE(held.begin()->second == 70);
}

TEST_CASE("concurrent unordered map applies conditional updates", "[concurrent_unordered_map]") {
    concurrent_unordered_map<int, int> values;
    REQUIRE(values.put_if_absent(1, 2));
    REQUIRE_FALSE(values.put_if_absent(1, 3));
    REQUIRE(values.compute_if_absent(1, [](int) { return 9; }) == 2);
    REQUIRE(values.compute_if_absent(2, [](int key) { return key * 2; }) == 4);
    REQUIRE(values.compute_if_present(2, [](int value) { return value + 3; }));
    REQUIRE(values.merge_value(2, 5, [](int left, int right) { return left + right; }) == 12);
    REQUIRE(values.compute(2, [](int, const int *current) { return *current + 1; }) == 13);
    REQUIRE_FALSE(values.replace_if_equal(2, 7, 20));
    REQUIRE(values.replace_if_equal(2, 13, 20));
    REQUIRE_FALSE(values.erase_if_equal(2, 12));
    REQUIRE(values.erase_if_equal(2, 20));
    REQUIRE(values.count(2) == 0);
    REQUIRE(values.size() == 1);
    REQUIRE(values.equal_range_copy(1).size() == 1);
    REQUIRE(values.compute(3, [](int key, const int *current) { return current ? *current : key; }) == 3);
    REQUIRE(values.size() == 2);
    values.reserve(100);
    values.rehash(128);
    REQUIRE(values.bucket_count() >= 128);
    REQUIRE(values.bucket_size(values.bucket(1)) == 1);
    REQUIRE(values.load_factor() > 0.0f);
    values.max_load_factor(2.0f);
    REQUIRE(values.max_load_factor() == 2.0f);
    auto node = values.extract(1);
    REQUIRE_FALSE(node.empty());
    REQUIRE(values.empty() == false);
    REQUIRE(values.insert(node));
    REQUIRE(node.empty());
}

TEST_CASE("concurrent unordered multimap keeps equivalent keys", "[concurrent_unordered_multimap]") {
    concurrent_unordered_multimap<int, int> values(128);
    REQUIRE(values.bucket_count() >= 128);
    REQUIRE(values.emplace(1, 2));
    REQUIRE(values.emplace(1, 3));
    REQUIRE(values.emplace(2, 4));
    REQUIRE(values.size() == 3);
    REQUIRE(values.count(1) == 2);
    auto range = values.equal_range_copy(1);
    REQUIRE(range.size() == 2);
    REQUIRE((range[0] == 2 || range[0] == 3));
    REQUIRE((range[1] == 2 || range[1] == 3));
    REQUIRE(range[0] != range[1]);
    REQUIRE(values.erase(1) == 2);
    REQUIRE(values.size() == 1);
    REQUIRE(values.snapshot().size() == 1);
    auto node = values.extract(2);
    REQUIRE_FALSE(node.empty());
    REQUIRE(values.insert(node));
    REQUIRE(node.empty());
}

TEST_CASE("concurrent unordered map computes a missing key once", "[concurrent_unordered_map][concurrency]") {
    concurrent_unordered_map<int, int> values;
    int invocations = 0;
    int results[2]{};
    rainy::foundation::concurrency::thread first(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        results[0] = values.compute_if_absent(1, [&](int) {
            ++invocations;
            return 17;
        });
    });
    rainy::foundation::concurrency::thread second(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        results[1] = values.compute_if_absent(1, [&](int) {
            ++invocations;
            return 17;
        });
    });
    first.join();
    second.join();
    REQUIRE(invocations == 1);
    REQUIRE(results[0] == 17);
    REQUIRE(results[1] == 17);
}

namespace {
    struct constant_hash {
        decltype(sizeof(0)) operator()(int) const noexcept {
            return 0;
        }
    };
}

TEST_CASE("concurrent unordered map preserves colliding keys", "[concurrent_unordered_map]") {
    concurrent_unordered_map<int, int, constant_hash> values;
    for (int key = 0; key < 128; ++key) {
        REQUIRE(values.try_emplace(key, key * 3));
    }
    REQUIRE(values.size() == 128);
    REQUIRE(values.bucket_size(values.bucket(0)) == 128);
    for (int key = 0; key < 128; ++key) {
        REQUIRE(values.at(key) == key * 3);
        REQUIRE_FALSE(values.try_emplace(key, -1));
    }
    for (int key = 0; key < 128; key += 2) {
        REQUIRE(values.erase(key) == 1);
    }
    REQUIRE(values.size() == 64);
    for (int key = 0; key < 128; ++key) {
        REQUIRE(values.contains(key) == (key % 2 == 1));
    }
}

TEST_CASE("concurrent unordered map keeps nodes on duplicate insertion", "[concurrent_unordered_map]") {
    concurrent_unordered_map<int, int> source;
    concurrent_unordered_map<int, int> target;
    REQUIRE(source.emplace(1, 10));
    REQUIRE(target.emplace(1, 20));
    auto node = source.extract(1);
    REQUIRE(source.empty());
    REQUIRE_FALSE(target.insert(node));
    REQUIRE_FALSE(node.empty());
    REQUIRE(target.at(1) == 20);
    REQUIRE(source.insert(node));
    REQUIRE(node.empty());
    REQUIRE(source.at(1) == 10);
    auto transferred = source.extract(1);
    concurrent_unordered_map<int, int> empty_target;
    REQUIRE(empty_target.insert(transferred));
    REQUIRE(transferred.empty());
    REQUIRE(empty_target.at(1) == 10);
}

TEST_CASE("concurrent unordered multimap counts collisions and duplicates", "[concurrent_unordered_multimap]") {
    concurrent_unordered_multimap<int, int, constant_hash> values;
    for (int key = 0; key < 8; ++key) {
        for (int value = 0; value < 4; ++value) {
            REQUIRE(values.emplace(key, key * 10 + value));
        }
    }
    REQUIRE(values.size() == 32);
    for (int key = 0; key < 8; ++key) {
        REQUIRE(values.count(key) == 4);
        auto range = values.equal_range_copy(key);
        REQUIRE(range.size() == 4);
        bool seen[4]{};
        for (int value: range) {
            REQUIRE(value / 10 == key);
            REQUIRE_FALSE(seen[value % 10]);
            seen[value % 10] = true;
        }
    }
    REQUIRE(values.erase(3) == 4);
    REQUIRE(values.count(3) == 0);
    REQUIRE(values.size() == 28);
}

TEST_CASE("concurrent unordered map preserves state after a failed computation", "[concurrent_unordered_map]") {
    concurrent_unordered_map<int, int> values;
    REQUIRE_THROWS(values.compute_if_absent(1, [](int) -> int { throw 5; }));
    REQUIRE(values.empty());
    REQUIRE(values.try_emplace(1, 10));
    REQUIRE_THROWS(values.compute(1, [](int, const int *) -> int { throw 7; }));
    REQUIRE_THROWS(values.compute_if_present(1, [](int) -> int { throw 8; }));
    REQUIRE(values.at(1) == 10);
    REQUIRE(values.size() == 1);
}

TEST_CASE("concurrent unordered map serializes updates to one key", "[concurrent_unordered_map][concurrency]") {
    concurrent_unordered_map<int, int> values;
    REQUIRE(values.try_emplace(1, 0));
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 8; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
            for (int i = 0; i < 500; ++i) {
                values.compute_if_present(1, [](int value) { return value + 1; });
            }
        });
    }
    threads.clear();
    REQUIRE(values.at(1) == 4000);
    REQUIRE(values.size() == 1);
}

TEST_CASE("concurrent unordered map covers range and observer operations", "[concurrent_unordered_map]") {
    rainy::core::container::pair<const int, int> input[]{{1, 10}, {2, 20}, {1, 30}};
    concurrent_unordered_map<int, int> values(input, input + 3, 128);
    REQUIRE(values.size() == 2);
    REQUIRE(values.bucket_count() >= 128);
    REQUIRE(values.get_or_default(1, -1) == 10);
    REQUIRE(values.get_or_default(9, -1) == -1);
    REQUIRE(values.replace(2, 25));
    REQUIRE_FALSE(values.replace(9, 25));
    REQUIRE(values.at(2) == 25);
    REQUIRE(values.hash_function()(1) == rainy::utility::hash<int>{}(1));
    REQUIRE(values.key_eq()(1, 1));
    REQUIRE(values.get_allocator() == values.get_allocator());
    REQUIRE(values.max_size() >= values.size());
    REQUIRE(values.max_bucket_count() >= values.bucket_count());
    int sum = 0;
    values.for_each([&](const auto &entry) { sum += entry.second; });
    REQUIRE(sum == 35);
    REQUIRE(values.erase_if([](const auto &entry) { return entry.first == 1; }) == 1);
    REQUIRE(values.size() == 1);
    values.clear();
    REQUIRE(values.empty());
    REQUIRE(values.snapshot().empty());
}

TEST_CASE("concurrent unordered multimap preserves range insertions", "[concurrent_unordered_multimap]") {
    concurrent_unordered_multimap<int, int> values;
    rainy::core::container::pair<const int, int> input[]{{1, 10}, {1, 20}, {2, 30}};
    values.insert_range(input);
    REQUIRE(values.size() == 3);
    REQUIRE(values.count(1) == 2);
    REQUIRE(values.erase_if([](const auto &entry) { return entry.second == 20; }) == 1);
    REQUIRE(values.count(1) == 1);
    REQUIRE(values.equal_range_copy(1).size() == 1);
    REQUIRE(values.erase(1) == 1);
    REQUIRE(values.erase(1) == 0);
    REQUIRE(values.size() == 1);
}

TEST_CASE("concurrent unordered multimap retains all parallel duplicates", "[concurrent_unordered_multimap][concurrency]") {
    concurrent_unordered_multimap<int, int> values;
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&values, worker] {
            for (int i = 0; i < 250; ++i) {
                values.emplace(i % 5, worker * 250 + i);
            }
        });
    }
    threads.clear();
    REQUIRE(values.size() == 1000);
    for (int key = 0; key < 5; ++key) {
        REQUIRE(values.count(key) == 200);
        REQUIRE(values.equal_range_copy(key).size() == 200);
    }
    bool seen[1000]{};
    for (const auto &entry: values.snapshot()) {
        REQUIRE(entry.second >= 0);
        REQUIRE(entry.second < 1000);
        REQUIRE_FALSE(seen[entry.second]);
        seen[entry.second] = true;
    }
    for (bool present: seen) {
        REQUIRE(present);
    }
}

TEST_CASE("concurrent unordered maps traverse all entries under a guard",
          "[concurrent_unordered_map][concurrent_unordered_multimap]") {
    concurrent_unordered_map<int, int> unique;
    concurrent_unordered_multimap<int, int> multi;
    {
        auto guard = unique.read();
        REQUIRE(guard.begin() == guard.end());
    }
    for (int key = 0; key < 100; ++key) {
        REQUIRE(unique.emplace(key, key + 1));
        REQUIRE(multi.emplace(key % 10, key + 1));
    }
    int unique_sum = 0;
    int unique_count = 0;
    {
        auto guard = unique.read();
        for (auto entry: guard) {
            unique_sum += entry.second;
            ++unique_count;
        }
    }
    int multi_sum = 0;
    int multi_count = 0;
    {
        auto guard = multi.read();
        for (auto entry: guard) {
            multi_sum += entry.second;
            ++multi_count;
        }
    }
    REQUIRE(unique_count == 100);
    REQUIRE(multi_count == 100);
    REQUIRE(unique_sum == 5050);
    REQUIRE(multi_sum == 5050);
}

TEST_CASE("concurrent unordered map read guard blocks writers", "[concurrent_unordered_map][concurrency]") {
    concurrent_unordered_map<int, int> values;
    rainy::core::concurrency::atomic<bool> started{false};
    rainy::core::concurrency::atomic<bool> completed{false};
    rainy::foundation::concurrency::thread writer;
    bool completed_while_guarded = true;
    {
        auto guard = values.read();
        writer.start([&] {
            started.store(true);
            values.try_emplace(1, 2);
            completed.store(true);
        });
        while (!started.load()) {
        }
        rainy::foundation::concurrency::thread::sleep_for(5);
        completed_while_guarded = completed.load();
    }
    writer.join();
    REQUIRE_FALSE(completed_while_guarded);
    REQUIRE(completed.load());
    REQUIRE(values.at(1) == 2);
}

TEST_CASE("concurrent unordered map merge keeps conflicting source nodes", "[concurrent_unordered_map]") {
    concurrent_unordered_map<int, int> destination;
    concurrent_unordered_map<int, int> source;
    REQUIRE(destination.emplace(1, 10));
    REQUIRE(source.emplace(1, 20));
    REQUIRE(source.emplace(2, 30));
    const int *original_address = nullptr;
    REQUIRE(source.with_value(2, [&](const int &value) { original_address = &value; }));
    destination.merge(source);
    REQUIRE(destination.size() == 2);
    REQUIRE(source.size() == 1);
    REQUIRE(destination.at(1) == 10);
    REQUIRE(destination.at(2) == 30);
    const int *transferred_address = nullptr;
    REQUIRE(destination.with_value(2, [&](const int &value) { transferred_address = &value; }));
    REQUIRE(transferred_address == original_address);
    REQUIRE(source.at(1) == 20);
    destination.merge(destination);
    REQUIRE(destination.size() == 2);
}

TEST_CASE("concurrent unordered multimap merge transfers every node", "[concurrent_unordered_multimap]") {
    concurrent_unordered_multimap<int, int> destination;
    concurrent_unordered_multimap<int, int> source;
    REQUIRE(destination.emplace(1, 10));
    REQUIRE(source.emplace(1, 20));
    REQUIRE(source.emplace(1, 30));
    REQUIRE(source.emplace(2, 40));
    destination.merge(source);
    REQUIRE(source.empty());
    REQUIRE(destination.size() == 4);
    REQUIRE(destination.count(1) == 3);
    REQUIRE(destination.count(2) == 1);
}

TEST_CASE("concurrent unordered maps merge safely in opposite directions", "[concurrent_unordered_map][concurrency]") {
    concurrent_unordered_map<int, int> left;
    concurrent_unordered_map<int, int> right;
    for (int key = 0; key < 100; ++key) {
        REQUIRE(left.emplace(key, key));
        REQUIRE(right.emplace(key + 100, key + 100));
    }
    rainy::foundation::concurrency::thread first(rainy::foundation::concurrency::thread::policy::auto_join,
                                                 [&] { left.merge(right); });
    rainy::foundation::concurrency::thread second(rainy::foundation::concurrency::thread::policy::auto_join,
                                                  [&] { right.merge(left); });
    first.join();
    second.join();
    REQUIRE(left.size() + right.size() == 200);
    bool seen[200]{};
    for (const auto &entry: left.snapshot()) {
        REQUIRE_FALSE(seen[entry.first]);
        seen[entry.first] = true;
    }
    for (const auto &entry: right.snapshot()) {
        REQUIRE_FALSE(seen[entry.first]);
        seen[entry.first] = true;
    }
    for (bool present: seen) {
        REQUIRE(present);
    }
}
