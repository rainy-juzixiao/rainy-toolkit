#include <catch2/catch_test_macros.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/foundation/collections/concurrency/atomic_grow_array.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

using rainy::foundation::collections::concurrency::atomic_grow_array;

namespace {
    struct gated_value {
        int value = 0;
        rainy::core::concurrency::atomic<bool> *entered = nullptr;
        rainy::core::concurrency::atomic<bool> *released = nullptr;

        gated_value() = default;
        gated_value(int input, rainy::core::concurrency::atomic<bool> *entry, rainy::core::concurrency::atomic<bool> *release) :
            value(input), entered(entry), released(release) {
        }
        gated_value(const gated_value &) = default;
        gated_value(gated_value &&) = default;
        gated_value &operator=(const gated_value &) = default;
        gated_value &operator=(gated_value &&other) {
            if (other.entered) {
                other.entered->store(true);
                while (!other.released->load()) {
                }
            }
            value = other.value;
            return *this;
        }
    };
}

TEST_CASE("atomic_grow_array grows without moving elements", "[atomic_grow_array]") {
    atomic_grow_array<int> values;
    REQUIRE(values.empty());
    values.reserve(8);
    REQUIRE(values.capacity() >= 8);
    REQUIRE(values.empty());
    values[0] = 17;
    int *first = &values[0];
    values[100] = 23;
    REQUIRE(values.size() == 101);
    REQUIRE(values.capacity() >= 101);
    REQUIRE(&values[0] == first);
    REQUIRE(values[0] == 17);
    REQUIRE(values[100] == 23);
    REQUIRE(values.try_get(101) == nullptr);
    REQUIRE(values.front() == 17);
    REQUIRE(values.back() == 23);
    REQUIRE(values.at(100) == 23);
    REQUIRE_THROWS(values.at(101));
    const auto &read_only = values;
    REQUIRE(read_only.at(0) == 17);
    REQUIRE(values.push_back(31) == 31);
    REQUIRE(values.size() == 102);
    REQUIRE(values.back() == 31);
    auto view = values.snapshot();
    REQUIRE(view.size() == 102);
    auto it = view.begin();
    REQUIRE(*it == 17);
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

TEST_CASE("atomic_grow_array reserves distinct append indices", "[atomic_grow_array][concurrency]") {
    atomic_grow_array<int> values;
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&values, worker] {
            for (int i = 0; i < 100; ++i) {
                values.push_back(worker + 1);
            }
        });
    }
    threads.clear();
    REQUIRE(values.size() == 400);
    int counts[4]{};
    for (auto value: values.snapshot()) {
        REQUIRE(value >= 1);
        REQUIRE(value <= 4);
        ++counts[value - 1];
    }
    for (auto count: counts) {
        REQUIRE(count == 100);
    }
}

TEST_CASE("atomic_grow_array publishes initialized append values", "[atomic_grow_array][concurrency]") {
    atomic_grow_array<int> values;
    rainy::foundation::concurrency::thread writer(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        for (int i = 1; i <= 400; ++i) {
            values.push_back(i);
        }
    });
    for (;;) {
        const auto count = values.size();
        for (atomic_grow_array<int>::size_type index = 0; index < count; ++index) {
            REQUIRE(values.at(index) == static_cast<int>(index + 1));
        }
        if (count == 400) {
            break;
        }
    }
    writer.join();
}

TEST_CASE("atomic_grow_array does not publish an append during assignment", "[atomic_grow_array][concurrency]") {
    atomic_grow_array<gated_value> values;
    rainy::core::concurrency::atomic<bool> entered{false};
    rainy::core::concurrency::atomic<bool> released{false};
    rainy::foundation::concurrency::thread writer(rainy::foundation::concurrency::thread::policy::auto_join,
                                                  [&] { values.push_back(gated_value(7, &entered, &released)); });
    while (!entered.load()) {
    }
    const auto observed_size = values.size();
    const auto *observed_value = values.try_get(0);
    released.store(true);
    writer.join();
    REQUIRE(observed_size == 0);
    REQUIRE(observed_value == nullptr);
    REQUIRE(values.size() == 1);
    REQUIRE(values.at(0).value == 7);
}

TEST_CASE("atomic_grow_array protects values across clear and repeated reclamation", "[atomic_grow_array][concurrency]") {
    atomic_grow_array<int> values;
    values[0] = 17;
    auto held = values.guarded_get(0);
    REQUIRE(held);
    REQUIRE(*held == 17);
    values[31] = 31;

    rainy::foundation::concurrency::thread clearer(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        values.clear();
        for (int i = 0; i < 150; ++i) {
            values.push_back(i);
            values.clear();
        }
    });
    clearer.join();

    REQUIRE(*held == 17);
    REQUIRE(values.empty());
    REQUIRE(values.capacity() == 0);
    REQUIRE_FALSE(values.guarded_get(0));
    REQUIRE(values.try_get(0) == nullptr);
    values.push_back(42);
    REQUIRE(values.at(0) == 42);
    REQUIRE(*held == 17);
}

TEST_CASE("atomic_grow_array guarded value outlives its owner", "[atomic_grow_array]") {
    auto held = [] {
        atomic_grow_array<int> values;
        values.push_back(57);
        return values.guarded_get(0);
    }();
    REQUIRE(held);
    REQUIRE(*held == 57);
}
