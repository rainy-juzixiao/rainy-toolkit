#include <catch2/catch_test_macros.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/foundation/collections/concurrency/concurrent_map.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

using rainy::foundation::collections::concurrency::concurrent_map;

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
