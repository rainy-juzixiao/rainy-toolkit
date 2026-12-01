#include <catch2/catch_test_macros.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/foundation/collections/concurrency/list.hpp>
#include <rainy/foundation/concurrency/thread.hpp>

using rainy::foundation::collections::concurrency::list;

TEST_CASE("concurrent bidirectional list protects snapshots during replacement", "[concurrent_list][concurrency]") {
    list<int> values;
    values.push_back(1);
    values.push_back(2);
    auto held = values.protected_snapshot();
    rainy::foundation::concurrency::thread writer(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        values.clear();
        values.push_back(3);
        for (int i = 0; i < 150; ++i) {
            auto latest = values.protected_snapshot();
            rainy::core::memory::hazard_pointer_domain<list<int>::snapshot_type>::global().reclaim();
        }
    });
    writer.join();
    REQUIRE(held.size() == 2);
    auto it = held.begin();
    REQUIRE(*it++ == 1);
    REQUIRE(*it == 2);
    REQUIRE(values.front() == 3);
}

TEST_CASE("concurrent bidirectional list protected snapshot outlives its owner", "[concurrent_list]") {
    auto held = [] {
        list<int> values;
        values.push_back(81);
        return values.protected_snapshot();
    }();
    rainy::core::memory::hazard_pointer_domain<list<int>::snapshot_type>::global().reclaim();
    REQUIRE(held.size() == 1);
    REQUIRE(*held.begin() == 81);
}

TEST_CASE("concurrent bidirectional list supports both ends", "[concurrent_list]") {
    list<int> values;
    REQUIRE(values.empty());
    values.push_back(2);
    values.push_front(1);
    values.emplace_back(3);
    REQUIRE(values.size() == 3);
    auto copy = values.snapshot();
    REQUIRE(copy == rainy::core::collections::vector<int>{1, 2, 3});
    {
        auto guard = values.read();
        auto it = guard.end();
        --it;
        REQUIRE(*it == 3);
        --it;
        REQUIRE(*it == 2);
        --it;
        REQUIRE(*it == 1);
    }
    {
        auto guard = values.write();
        auto it = guard.begin();
        ++it;
        guard->insert(it, 9);
    }
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{1, 9, 2, 3});
    int output = 0;
    REQUIRE(values.try_pop_front(output));
    REQUIRE(output == 1);
    REQUIRE(values.try_pop_back(output));
    REQUIRE(output == 3);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{9, 2});
    values.clear();
    REQUIRE_FALSE(values.try_pop_front(output));
}

TEST_CASE("concurrent bidirectional list serializes writers", "[concurrent_list][concurrency]") {
    list<int> values;
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&values, worker] {
            for (int i = 0; i < 100; ++i) {
                values.push_front(worker * 100 + i);
                values.push_back(worker * 100 + i);
            }
        });
    }
    threads.clear();
    REQUIRE(values.size() == 800);
    int count = 0;
    int output = 0;
    while (values.try_pop_front(output)) {
        ++count;
    }
    REQUIRE(count == 800);
    REQUIRE(values.empty());
}

TEST_CASE("concurrent bidirectional list supports sequence operations", "[concurrent_list]") {
    list<int> values;
    int first[]{2, 3};
    values.append_range(first);
    int prefix[]{0, 1};
    values.prepend_range(prefix);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{0, 1, 2, 3});
    REQUIRE(values.front() == 0);
    REQUIRE(values.back() == 3);
    values.reverse();
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{3, 2, 1, 0});
    values.sort();
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{0, 1, 2, 3});
    REQUIRE(values.remove_if([](int value) { return value % 2 == 0; }) == 2);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{1, 3});
    values.resize(4, 3);
    REQUIRE(values.unique() == 2);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{1, 3});
    values.pop_front();
    values.pop_back();
    REQUIRE(values.empty());
}

TEST_CASE("concurrent bidirectional list transfers nodes", "[concurrent_list]") {
    list<int> left;
    list<int> right;
    int a[]{1, 4};
    int b[]{2, 3};
    left.append_range(a);
    right.append_range(b);
    left.splice(1, right);
    REQUIRE(right.empty());
    REQUIRE(left.snapshot() == rainy::core::collections::vector<int>{1, 2, 3, 4});
    right.push_back(5);
    left.swap(right);
    REQUIRE(left.snapshot() == rainy::core::collections::vector<int>{5});
    REQUIRE(right.size() == 4);
    right.splice(0, right, 2, 2);
    REQUIRE(right.snapshot() == rainy::core::collections::vector<int>{3, 4, 1, 2});
    left.push_back(7);
    right.sort();
    left.sort();
    left.merge(right);
    REQUIRE(right.empty());
    REQUIRE(left.snapshot() == rainy::core::collections::vector<int>{1, 2, 3, 4, 5, 7});
}

TEST_CASE("concurrent bidirectional list constructs and assigns ranges", "[concurrent_list]") {
    int values[]{4, 5, 6};
    list<int> original(values, values + 3);
    list<int> copied(original);
    REQUIRE(copied.snapshot() == rainy::core::collections::vector<int>{4, 5, 6});
    list<int> moved(rainy::utility::move(copied));
    REQUIRE(copied.empty());
    REQUIRE(moved.snapshot() == rainy::core::collections::vector<int>{4, 5, 6});
    copied.assign(2, 7);
    REQUIRE(copied.snapshot() == rainy::core::collections::vector<int>{7, 7});
    copied = original;
    REQUIRE(copied.snapshot() == rainy::core::collections::vector<int>{4, 5, 6});
    REQUIRE(copied == original);
    copied.push_back(7);
    REQUIRE(original < copied);
    moved = rainy::utility::move(copied);
    REQUIRE(copied.empty());
    REQUIRE(moved.snapshot() == rainy::core::collections::vector<int>{4, 5, 6, 7});
}

TEST_CASE("concurrent bidirectional list transfers safely in both directions", "[concurrent_list][concurrency]") {
    list<int> left;
    list<int> right;
    left.push_back(1);
    right.push_back(2);
    rainy::foundation::concurrency::thread first(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        for (int i = 0; i < 100; ++i) {
            left.swap(right);
        }
    });
    rainy::foundation::concurrency::thread second(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        for (int i = 0; i < 100; ++i) {
            right.swap(left);
        }
    });
    first.join();
    second.join();
    REQUIRE(left.size() == 1);
    REQUIRE(right.size() == 1);
    REQUIRE(left.front() != right.front());
}

TEST_CASE("concurrent bidirectional list handles empty and overlapping ranges", "[concurrent_list]") {
    list<int> values;
    REQUIRE_THROWS(values.front());
    REQUIRE_THROWS(values.back());
    values.pop_front();
    values.pop_back();
    values.splice(0, values);
    REQUIRE(values.empty());
    int input[]{0, 1, 2, 3, 4};
    values.assign(input, input + 5);
    values.splice(2, values, 1, 3);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{0, 1, 2, 3, 4});
    values.splice(0, values, 2, 2);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{2, 3, 0, 1, 4});
    values.splice(values.size(), values, 0, 2);
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{0, 1, 4, 2, 3});
    values.assign(0, 7);
    REQUIRE(values.empty());
}

TEST_CASE("concurrent bidirectional list supports guarded iterator modifiers", "[concurrent_list]") {
    list<int> values;
    int input[]{1, 2, 3};
    values.assign_range(input);
    {
        auto guard = values.write();
        auto it = guard.begin();
        ++it;
        guard->erase(it);
        guard->insert(guard.end(), 4);
        int more[]{5, 6};
        guard.insert_range(guard.end(), more);
    }
    REQUIRE(values.snapshot() == rainy::core::collections::vector<int>{1, 3, 4, 5, 6});
    {
        auto guard = values.read();
        auto it = guard.rbegin();
        REQUIRE(*it++ == 6);
        REQUIRE(*it++ == 5);
        REQUIRE(*it++ == 4);
        REQUIRE(*it++ == 3);
        REQUIRE(*it++ == 1);
        REQUIRE(it == guard.rend());
    }
}

TEST_CASE("concurrent bidirectional list preserves every concurrent insertion", "[concurrent_list][concurrency]") {
    list<int> values;
    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&values, worker] {
            for (int i = 0; i < 200; ++i) {
                values.push_back(worker * 200 + i);
            }
        });
    }
    threads.clear();
    auto snapshot = values.snapshot();
    REQUIRE(snapshot.size() == 800);
    bool seen[800]{};
    for (int value: snapshot) {
        REQUIRE(value >= 0);
        REQUIRE(value < 800);
        REQUIRE_FALSE(seen[value]);
        seen[value] = true;
    }
    for (bool present: seen) {
        REQUIRE(present);
    }
}
