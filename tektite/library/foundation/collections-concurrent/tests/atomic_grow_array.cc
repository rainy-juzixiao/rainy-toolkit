#include <catch2/catch_test_macros.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/foundation/collections/concurrency/atomic_grow_array.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

using rainy::foundation::collections::concurrency::atomic_grow_array;

TEST_CASE("atomic_grow_array grows without moving elements", "[atomic_grow_array]") {
    atomic_grow_array<int> values;
    values[0] = 17;
    int *first = &values[0];
    values[100] = 23;
    REQUIRE(values.size() == 101);
    REQUIRE(values.capacity() >= 101);
    REQUIRE(&values[0] == first);
    REQUIRE(values[0] == 17);
    REQUIRE(values[100] == 23);
    REQUIRE(values.try_get(101) == nullptr);
}

TEST_CASE("atomic_grow_array supports concurrent growth", "[atomic_grow_array][concurrency]") {
    atomic_grow_array<int> values;
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&values, worker] {
            for (int i = 0; i < 100; ++i) {
                values[worker * 100 + i] = worker + 1;
            }
        });
    }
    threads.clear();
    REQUIRE(values.size() == 400);
    for (int worker = 0; worker < 4; ++worker) {
        for (int i = 0; i < 100; ++i) {
            REQUIRE(values[worker * 100 + i] == worker + 1);
        }
    }
}
