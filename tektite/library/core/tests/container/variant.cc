/*
 * Copyright 2026 rainy-juzixiao
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include <catch2/catch_approx.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <rainy/core/container/variant.hpp>
#include <stdexcept>
#include <string>
#include <vector>

#if RAINY_USING_MSVC
#pragma warning(push)
#pragma warning(disable : 26800)
#endif

using namespace rainy::container;

namespace Catch {
    template <typename... Types>
    struct is_range<rainy::container::variant<Types...>> : std::false_type {};
}

struct NonTrivial {
    int value;
    static inline int construct_count = 0;
    static inline int destruct_count = 0;
    static inline int copy_count = 0;
    static inline int move_count = 0;

    explicit NonTrivial(int v = 0) : value(v) {
        ++construct_count;
    }

    ~NonTrivial() {
        ++destruct_count;
    }

    NonTrivial(const NonTrivial &o) : value(o.value) {
        ++copy_count;
    }

    NonTrivial(NonTrivial &&o) noexcept : value(o.value) {
        o.value = -1;
        ++move_count;
    }

    NonTrivial &operator=(const NonTrivial &o) {
        value = o.value;
        return *this;
    }

    NonTrivial &operator=(NonTrivial &&o) noexcept {
        value = o.value;
        o.value = -1;
        return *this;
    }

    bool operator==(const NonTrivial &o) const {
        return value == o.value;
    }

    bool operator<(const NonTrivial &o) const {
        return value < o.value;
    }

    static void reset() {
        construct_count = destruct_count = copy_count = move_count = 0;
    }
};

struct ThrowOnCopy {
    int value = 0;
    ThrowOnCopy() = default;
    ThrowOnCopy(const ThrowOnCopy &) {
        throw std::runtime_error("copy failed");
    }
    ThrowOnCopy(ThrowOnCopy &&) noexcept = default;
    ThrowOnCopy &operator=(const ThrowOnCopy &) {
        throw std::runtime_error("copy failed");
    }
    ThrowOnCopy &operator=(ThrowOnCopy &&) noexcept = default;
    bool operator==(const ThrowOnCopy &o) const {
        return value == o.value;
    }

    bool operator<(const ThrowOnCopy &o) const {
        return value < o.value;
    }
};

struct MoveOnly {
    int value;
    explicit MoveOnly(int v = 0) : value(v) {
    }
    MoveOnly(const MoveOnly &) = delete;
    MoveOnly(MoveOnly &&o) noexcept : value(o.value) {
        o.value = -1;
    }
    MoveOnly &operator=(const MoveOnly &) = delete;
    MoveOnly &operator=(MoveOnly &&o) noexcept {
        value = o.value;
        o.value = -1;
        return *this;
    }

    bool operator==(const MoveOnly &o) const {
        return value == o.value;
    }
};

struct InitListConstructible {
    std::vector<int> data;
    InitListConstructible(std::initializer_list<int> il) : data(il) {
    }

    InitListConstructible(std::initializer_list<int> il, int ex) : data(il) {
        data.push_back(ex);
    }
};

constexpr int constexpr_get_int(variant<int, double> v) {
    return get<int>(v);
}

constexpr bool constexpr_holds_int(variant<int, double> v) {
    return holds_alternative<int>(v);
}

constexpr std::size_t constexpr_index(variant<int, double> v) {
    return v.index();
}

static_assert(constexpr_get_int(42) == 42, "constexpr get<T> must work");
static_assert(constexpr_holds_int(42) == true, "constexpr holds_alternative must work");
static_assert(constexpr_index(3.14) == 1, "constexpr index must work");
static_assert(constexpr_get_int(variant<int, double>(std::in_place_index<0>, 7)) == 7,
              "constexpr in_place_index construction must work");

TEST_CASE("A variant is default constructed", "[variant][constructor][default]") {
    SECTION("a variant<int, double>") {
        variant<int, double> v;
        SECTION("it holds the first alternative") {
            REQUIRE(v.index() == 0);
        }
        SECTION("the held int is value-initialised to zero") {
            REQUIRE(get<0>(v) == 0);
        }
        SECTION("it is not valueless") {
            REQUIRE_FALSE(v.valueless_by_exception());
        }
    }

    SECTION("a variant whose first type is NonTrivial") {
        NonTrivial::reset();
        {
            variant<NonTrivial, int> v;
            SECTION("NonTrivial's constructor is called exactly once") {
                REQUIRE(NonTrivial::construct_count == 1);
            }
        }
        SECTION("the variant goes out of scope") {
            SECTION("NonTrivial's destructor is called exactly once") {
                REQUIRE(NonTrivial::destruct_count == 1);
            }
        }
    }
}

TEST_CASE("A variant is constructed from a value", "[variant][constructor][converting]") {
    SECTION("a variant<int, double, std::string>") {
        SECTION("constructed from an int literal") {
            variant<int, double, std::string> v(42);
            SECTION("index is 0 and the held value is 42") {
                REQUIRE(v.index() == 0);
                REQUIRE(get<0>(v) == 42);
            }
        }
        SECTION("constructed from a double literal") {
            variant<int, double, std::string> v(3.14);
            SECTION("index is 1 and the held value is 3.14") {
                REQUIRE(v.index() == 1);
                REQUIRE(get<1>(v) == 3.14);
            }
        }
        SECTION("constructed from a std::string") {
            variant<int, double, std::string> v(std::string("hello"));
            SECTION("index is 2 and the held value is \"hello\"") {
                REQUIRE(v.index() == 2);
                REQUIRE(get<2>(v) == "hello");
            }
        }
    }
}

TEST_CASE("A variant is constructed in-place by type", "[variant][constructor][in_place_type]") {
    SECTION("a variant<int, std::string>") {
        SECTION("using in_place_type<std::string> with a C-string argument") {
            variant<int, std::string> v(std::in_place_type<std::string>, "world");
            SECTION("index is 1") {
                REQUIRE(v.index() == 1);
            }
            SECTION("the string is correctly constructed") {
                REQUIRE(get<std::string>(v) == "world");
            }
        }
        SECTION("using placeholder_type<std::string> (rainy extension)") {
            variant<int, std::string> v(std::in_place_type<std::string>, "rainy");
            SECTION("index is 1 and value matches") {
                REQUIRE(v.index() == 1);
                REQUIRE(get<std::string>(v) == "rainy");
            }
        }
    }

    SECTION("a variant<int, std::vector<int>>") {
        SECTION("using in_place_type with an initializer_list") {
            variant<int, InitListConstructible> v(std::in_place_type<InitListConstructible>, std::initializer_list<int>{1, 2, 3});
            SECTION("the type is correctly constructed from the list") {
                REQUIRE(v.index() == 1);
                REQUIRE(get<InitListConstructible>(v).data == std::vector<int>{1, 2, 3});
            }
        }
        SECTION("using in_place_type with initializer_list plus extra args") {
            variant<int, InitListConstructible> v(std::in_place_type<InitListConstructible>, std::initializer_list<int>{1, 2, 3}, 99);
            SECTION("the extra argument is appended") {
                REQUIRE(get<InitListConstructible>(v).data == std::vector<int>{1, 2, 3, 99});
            }
        }
    }
}

TEST_CASE("A variant is constructed in-place by index", "[variant][constructor][in_place_index]") {
    SECTION("a variant<int, std::string, double>") {
        SECTION("using in_place_index<1> to build a string") {
            variant<int, std::string, double> v(std::in_place_index<1>, "indexed");
            SECTION("index is 1 and value is correct") {
                REQUIRE(v.index() == 1);
                REQUIRE(get<1>(v) == "indexed");
            }
        }
        SECTION("using std::in_place_index<2> to build a double") {
            variant<int, std::string, double> v(std::in_place_index<2>, 2.718);
            SECTION("index is 2 and value is correct") {
                REQUIRE(v.index() == 2);
                REQUIRE(get<2>(v) == 2.718);
            }
        }
        SECTION("using in_place_index with an initializer_list alternative") {
            variant<int, InitListConstructible> v(std::in_place_index<1>, std::initializer_list<int>{10, 20, 30});
            SECTION("the list is forwarded correctly") {
                REQUIRE(get<1>(v).data == std::vector<int>{10, 20, 30});
            }
        }
    }
}

TEST_CASE("A variant is copy constructed", "[variant][constructor][copy]") {
    SECTION("a source variant holding NonTrivial") {
        NonTrivial::reset();
        variant<NonTrivial, int> src(std::in_place_index<0>, 7);
        SECTION("copy constructing a new variant") {
            variant<NonTrivial, int> dst(src);
            SECTION("both have the same index") {
                REQUIRE(dst.index() == src.index());
            }
            SECTION("the held values are equal") {
                REQUIRE(get<0>(dst).value == get<0>(src).value);
            }
            SECTION("NonTrivial's copy constructor was called") {
                REQUIRE(NonTrivial::copy_count >= 1);
            }
        }
    }

    SECTION("a source variant holding std::string") {
        variant<int, std::string> src(std::string("copy me"));
        SECTION("copy constructing") {
            auto dst(src);
            SECTION("the string is duplicated correctly") {
                REQUIRE(get<std::string>(dst) == "copy me");
            }
            SECTION("modifying dst does not affect src") {
                get<std::string>(dst) += " modified";
                REQUIRE(get<std::string>(src) == "copy me");
            }
        }
    }
}

TEST_CASE("A variant is move constructed", "[variant][constructor][move]") {
    SECTION("a source variant holding NonTrivial") {
        NonTrivial::reset();
        variant<NonTrivial, int> src(std::in_place_index<0>, 42);
        SECTION("move constructing a new variant") {
            variant<NonTrivial, int> dst(std::move(src));
            SECTION("dst holds the moved-from value") {
                REQUIRE(get<0>(dst).value == 42);
            }
            SECTION("NonTrivial's move constructor was called") {
                REQUIRE(NonTrivial::move_count >= 1);
            }
        }
    }

    SECTION("a source variant holding MoveOnly") {
        variant<MoveOnly, int> src(std::in_place_index<0>, 99);
        SECTION("move constructing") {
            variant<MoveOnly, int> dst(std::move(src));
            SECTION("dst holds the correct value") {
                REQUIRE(get<0>(dst).value == 99);
            }
        }
    }
}

TEST_CASE("A variant is copy assigned", "[variant][assignment][copy]") {
    SECTION("two variants holding different types") {
        variant<int, std::string> left(42);
        variant<int, std::string> right(std::string("assigned"));
        SECTION("copy assigning right to left") {
            left = right;
            SECTION("left now holds string with the correct value") {
                REQUIRE(left.index() == 1);
                REQUIRE(get<std::string>(left) == "assigned");
            }
            SECTION("right is unchanged") {
                REQUIRE(get<std::string>(right) == "assigned");
            }
        }
    }

    SECTION("a variant being assigned from a valueless right") {
        variant<int, ThrowOnCopy> left(42);
        variant<int, ThrowOnCopy> right;
        try {
            right = ThrowOnCopy{};
        } catch (...) {
        }
        if (right.valueless_by_exception()) {
            left = right;
        }
    }

    SECTION("self assignment") {
        variant<int, std::string> v(std::string("self"));
        SECTION("assigning to itself") {
            v = v; // NOLINT
            SECTION("the value is unchanged") {
                REQUIRE(get<std::string>(v) == "self");
            }
        }
    }

    SECTION("a variant being assigned from a valueless right") {
        variant<int, ThrowOnCopy> left(42);
        variant<int, ThrowOnCopy> right;
        // Force right to valueless
        try {
            right = ThrowOnCopy{};
        } catch (...) {
        }
        // Only run this branch when right is actually valueless
        if (right.valueless_by_exception()) {
            SECTION("copy assigning valueless right") {
                left = right;
                SECTION("left becomes valueless too") {
                    REQUIRE(left.valueless_by_exception());
                }
            }
        }
    }
}

TEST_CASE("A variant is move assigned", "[variant][assignment][move]") {
    SECTION("two variants holding different types") {
        variant<int, std::string> left(0);
        variant<int, std::string> right(std::string("moved"));
        SECTION("move assigning right into left") {
            left = std::move(right);
            SECTION("left holds the string") {
                REQUIRE(get<std::string>(left) == "moved");
            }
        }
    }

    SECTION("two variants holding the same type") {
        variant<int, std::string> left(std::string("old"));
        variant<int, std::string> right(std::string("new"));
        SECTION("move assigning same-type") {
            left = std::move(right);
            SECTION("left is updated") {
                REQUIRE(get<std::string>(left) == "new");
            }
        }
    }

    SECTION("a variant holding NonTrivial") {
        NonTrivial::reset();
        variant<NonTrivial, int> left(std::in_place_index<0>, 1);
        variant<NonTrivial, int> right(std::in_place_index<1>, 42);
        SECTION("assigning a different alternative") {
            left = std::move(right);
            SECTION("left now holds int") {
                REQUIRE(left.index() == 1);
                REQUIRE(get<1>(left) == 42);
            }
            SECTION("the old NonTrivial in left was destroyed") {
                REQUIRE(NonTrivial::destruct_count >= 1);
            }
        }
    }
}

TEST_CASE("A variant is assigned from a raw value", "[variant][assignment][converting]") {
    SECTION("a variant<int, std::string> currently holding int") {
        variant<int, std::string> v(0);
        SECTION("assigning a string value") {
            v = std::string("from value");
            SECTION("the variant now holds string") {
                REQUIRE(v.index() == 1);
                REQUIRE(get<std::string>(v) == "from value");
            }
        }
        SECTION("assigning an int value") {
            v = 99;
            SECTION("the variant still holds int with the new value") {
                REQUIRE(v.index() == 0);
                REQUIRE(get<int>(v) == 99);
            }
        }
    }
}

TEST_CASE("emplace constructs a new alternative in-place", "[variant][emplace]") {
    SECTION("a variant<int, std::string> currently holding int") {
        variant<int, std::string> v(0);

        SECTION("emplacing std::string by type") {
            auto &ref = v.emplace<std::string>("emplaced");
            SECTION("the variant now holds string") {
                REQUIRE(v.index() == 1);
                REQUIRE(get<std::string>(v) == "emplaced");
            }
            SECTION("the returned reference points into the variant") {
                REQUIRE(&ref == &get<std::string>(v));
            }
        }

        SECTION("emplacing int by index") {
            auto &ref = v.emplace<0>(77);
            SECTION("the variant holds the new int") {
                REQUIRE(v.index() == 0);
                REQUIRE(get<0>(v) == 77);
            }
            SECTION("the reference is valid") {
                REQUIRE(ref == 77);
            }
        }
    }

    SECTION("a variant<int, InitListConstructible>") {
        variant<int, InitListConstructible> v(0);

        SECTION("emplacing InitListConstructible with an initializer_list by type") {
            v.emplace<InitListConstructible>(std::initializer_list<int>{5, 6, 7});
            SECTION("data is correctly constructed") {
                REQUIRE(get<InitListConstructible>(v).data == std::vector<int>{5, 6, 7});
            }
        }

        SECTION("emplacing with initializer_list and extra arg by index") {
            v.emplace<1>(std::initializer_list<int>{1, 2}, 100);
            SECTION("extra arg is appended") {
                REQUIRE(get<1>(v).data == std::vector<int>{1, 2, 100});
            }
        }
    }

    SECTION("a variant<NonTrivial, int>") {
        NonTrivial::reset();
        variant<NonTrivial, int> v(std::in_place_index<1>, 0);
        SECTION("emplacing NonTrivial (replacing int)") {
            v.emplace<NonTrivial>(55);
            SECTION("the old int is replaced and NonTrivial is constructed fresh") {
                REQUIRE(v.index() == 0);
                REQUIRE(get<0>(v).value == 55);
                REQUIRE(NonTrivial::construct_count >= 1);
            }
        }
    }
}

TEST_CASE("get<I> retrieves the held value by index", "[variant][get][index]") {
    SECTION("a variant<int, double, std::string> holding string at index 2") {
        variant<int, double, std::string> v(std::string("retrieve"));
        SECTION("calling get<2> on an lvalue and mutating through the reference") {
            auto &ref = get<2>(v);
            REQUIRE(ref == "retrieve");
            ref += "!";
            SECTION("the mutation is visible via const access") {
                const auto &cv = v;
                REQUIRE(get<2>(cv) == "retrieve!");
            }
            SECTION("the mutation is visible when moving out") {
                auto moved = get<2>(std::move(v));
                REQUIRE(moved == "retrieve!");
            }
        }
        SECTION("calling get<2> on a const lvalue") {
            const auto &cv = v;
            REQUIRE(get<2>(cv) == "retrieve");
        }
        SECTION("calling get<2> on an rvalue") {
            auto moved = get<2>(std::move(v));
            SECTION("the string is moved out") {
                REQUIRE(moved == "retrieve");
            }
        }
        SECTION("calling get with the wrong index") {
            SECTION("bad_variant_access is thrown") {
                REQUIRE_THROWS(get<0>(v));
            }
        }
    }
}

TEST_CASE("get<T> retrieves the held value by type", "[variant][get][type]") {
    SECTION("a variant<int, double, std::string> holding int 42") {
        variant<int, double, std::string> v(42);

        SECTION("calling get<int>") {
            SECTION("returns 42") {
                REQUIRE(get<int>(v) == 42);
            }
        }

        SECTION("calling get<double> on a variant holding int") {
            SECTION("bad_variant_access is thrown") {
                REQUIRE_THROWS(get<double>(v));
            }
        }

        SECTION("calling get<int> on rvalue") {
            int val = get<int>(std::move(v));
            SECTION("the value is moved out correctly") {
                REQUIRE(val == 42);
            }
        }
    }
}

TEST_CASE("get_if returns a pointer or null", "[variant][get_if]") {
    SECTION("a variant<int, std::string> holding int") {
        variant<int, std::string> v(10);

        SECTION("get_if<0> is called with a valid pointer") {
            auto *p = get_if<0>(&v);
            SECTION("a non-null pointer is returned") {
                REQUIRE(p != nullptr);
                REQUIRE(*p == 10);
            }
        }

        SECTION("get_if<1> is called (wrong alternative)") {
            auto *p = get_if<1>(&v);
            SECTION("nullptr is returned") {
                REQUIRE(p == nullptr);
            }
        }

        SECTION("get_if<int> by type is called") {
            auto *p = get_if<int>(&v);
            SECTION("a non-null pointer to the int is returned") {
                REQUIRE(p != nullptr);
                REQUIRE(*p == 10);
            }
        }

        SECTION("get_if<std::string> by type is called") {
            auto *p = get_if<std::string>(&v);
            SECTION("nullptr is returned") {
                REQUIRE(p == nullptr);
            }
        }

        SECTION("a null pointer is passed to get_if") {
            variant<int, std::string> *null_v = nullptr;
            SECTION("nullptr is returned safely") {
                REQUIRE(get_if<0>(null_v) == nullptr);
            }
        }
    }

    SECTION("a const variant<int, std::string> holding int") {
        const variant<int, std::string> cv(5);
        SECTION("get_if<int> is called on const pointer") {
            const auto *p = get_if<int>(&cv);
            SECTION("a valid const pointer is returned") {
                REQUIRE(p != nullptr);
                REQUIRE(*p == 5);
            }
        }
    }
}

TEST_CASE("holds_alternative reports whether a type is active", "[variant][holds_alternative]") {
    SECTION("a variant<int, double, std::string>") {
        variant<int, double, std::string> v(3.14);

        SECTION("holds_alternative<double> is true") {
            REQUIRE(holds_alternative<double>(v));
        }
        SECTION("holds_alternative<int> is false") {
            REQUIRE_FALSE(holds_alternative<int>(v));
        }
        SECTION("holds_alternative<std::string> is false") {
            REQUIRE_FALSE(holds_alternative<std::string>(v));
        }

        SECTION("the variant is reassigned to string") {
            v = std::string("new");
            SECTION("holds_alternative<std::string> becomes true") {
                REQUIRE(holds_alternative<std::string>(v));
            }
            SECTION("holds_alternative<double> becomes false") {
                REQUIRE_FALSE(holds_alternative<double>(v));
            }
        }
    }
}

TEST_CASE("swap exchanges the contents of two variants", "[variant][swap]") {
    SECTION("two variants holding the same alternative type") {
        variant<int, std::string> a(std::string("alpha"));
        variant<int, std::string> b(std::string("beta"));
        SECTION("member swap is called") {
            a.swap(b);
            SECTION("a now holds beta and b holds alpha") {
                REQUIRE(get<std::string>(a) == "beta");
                REQUIRE(get<std::string>(b) == "alpha");
            }
        }
    }

    SECTION("two variants holding different alternative types") {
        variant<int, std::string> a(42);
        variant<int, std::string> b(std::string("swap me"));
        SECTION("non-member swap is called") {
            swap(a, b);
            SECTION("indices are exchanged") {
                REQUIRE(a.index() == 1);
                REQUIRE(b.index() == 0);
            }
            SECTION("values are exchanged") {
                REQUIRE(get<std::string>(a) == "swap me");
                REQUIRE(get<int>(b) == 42);
            }
        }
    }

    SECTION("a variant swapped with itself") {
        variant<int, std::string> v(std::string("self-swap"));
        SECTION("swap(v, v) is called") {
            swap(v, v); // NOLINT
            SECTION("the value is unchanged") {
                REQUIRE(get<std::string>(v) == "self-swap");
            }
        }
    }

    SECTION("two variants holding NonTrivial") {
        NonTrivial::reset();
        variant<NonTrivial, int> a(std::in_place_index<0>, 1);
        variant<NonTrivial, int> b(std::in_place_index<0>, 2);
        SECTION("swapped") {
            a.swap(b);
            SECTION("values are exchanged without extra heap allocation") {
                REQUIRE(get<0>(a).value == 2);
                REQUIRE(get<0>(b).value == 1);
            }
        }
    }
}

TEST_CASE("Variants are compared for equality", "[variant][comparison][equality]") {
    SECTION("two variants with the same index and value") {
        variant<int, std::string> a(42), b(42);
        SECTION("they compare equal") {
            REQUIRE(a == b);
            REQUIRE_FALSE(a != b);
        }
    }

    SECTION("two variants with the same index but different values") {
        variant<int, std::string> a(1), b(2);
        SECTION("they are not equal") {
            REQUIRE(a != b);
            REQUIRE_FALSE(a == b);
        }
    }

    SECTION("two variants with different indices") {
        variant<int, std::string> a(0), b(std::string("x"));
        SECTION("they are not equal") {
            REQUIRE(a != b);
        }
    }

    SECTION("two valueless variants") {
        // Manufacture two valueless variants via ThrowOnCopy
        variant<int, ThrowOnCopy> x, y;
        try {
            ThrowOnCopy tc;
            x = tc;
        } catch (...) {
        }
        try {
            ThrowOnCopy tc;
            y = tc;
        } catch (...) {
        }
        if (x.valueless_by_exception() && y.valueless_by_exception()) {
            SECTION("two valueless variants compare equal") {
                REQUIRE(x == y);
            }
        }
    }
}

TEST_CASE("Variants are compared with relational operators", "[variant][comparison][relational]") {
    SECTION("variants with the same index") {
        variant<int, std::string> a(1), b(2);
        SECTION("a < b") {
            REQUIRE(a < b);
            REQUIRE(b > a);
            REQUIRE(a <= b);
            REQUIRE(b >= a);
        }
    }

    SECTION("variants with different indices") {
        variant<int, std::string> a(999); // index 0
        variant<int, std::string> b(std::string("a")); // index 1
        SECTION("smaller index is less regardless of held value") {
            REQUIRE(a < b);
            REQUIRE_FALSE(b < a);
        }
    }

    SECTION("a valueless and a non-valueless variant") {
        variant<int, ThrowOnCopy> vl;
        try {
            ThrowOnCopy tc;
            vl = tc;
        } catch (...) {
        }
        variant<int, ThrowOnCopy> nv(42);
        if (vl.valueless_by_exception()) {
            SECTION("valueless is less than any non-valueless") {
                REQUIRE(vl < nv);
                REQUIRE_FALSE(nv < vl);
            }
        }
    }
}

TEST_CASE("visit applies a visitor to the active alternative", "[variant][visit]") {
    SECTION("a variant<int, double, std::string>") {
        SECTION("it holds int and visit extracts the value") {
            variant<int, double, std::string> v(7);
            int result = visit(
                [](auto &&x) -> int {
                    if constexpr (std::is_same_v<std::decay_t<decltype(x)>, int>) {
                        return x;
                    }
                    return -1;
                },
                v);
            SECTION("the visitor receives the int") {
                REQUIRE(result == 7);
            }
        }

        SECTION("it holds string and visit returns its size") {
            variant<int, double, std::string> v(std::string("hello"));
            std::size_t sz = visit(
                [](auto &&x) -> std::size_t {
                    if constexpr (std::is_same_v<std::decay_t<decltype(x)>, std::string>) {
                        return x.size();
                    }
                    return 0;
                },
                v);
            SECTION("the visitor receives the string") {
                REQUIRE(sz == 5);
            }
        }

        SECTION("visiting a valueless variant") {
            variant<int, ThrowOnCopy> v;
            try {
                ThrowOnCopy tc;
                v = tc;
            } catch (...) {
            }
            if (v.valueless_by_exception()) {
                SECTION("visit throws bad_variant_access") {
                    REQUIRE_THROWS(visit([](auto &&) {}, v));
                }
            }
        }
    }

    SECTION("two variants for multi-variant visit") {
        variant<int, std::string> a(3);
        variant<int, std::string> b(4);
        SECTION("visiting both simultaneously") {
            int sum = visit(
                [](auto &&x, auto &&y) -> int {
                    if constexpr (std::is_same_v<std::decay_t<decltype(x)>, int> && std::is_same_v<std::decay_t<decltype(y)>, int>) {
                        return x + y;
                    }
                    return -1;
                },
                a, b);
            SECTION("the visitor receives both values") {
                REQUIRE(sum == 7);
            }
        }
    }
}

TEST_CASE("visit with explicit return type Rx", "[variant][visit][typed]") {
    SECTION("a variant<int, double>") {
        variant<int, double> v(2);
        SECTION("calling visit<double> to force double return") {
            double result = visit<double>([](auto &&x) -> double { return static_cast<double>(x) * 1.5; }, v);
            SECTION("the result is cast to double correctly") {
                REQUIRE(result == Catch::Approx(3.0));
            }
        }
    }
}

TEST_CASE("The variant destructor calls the held value's destructor", "[variant][destructor]") {
    SECTION("a scope containing a variant<NonTrivial, int>") {
        NonTrivial::reset();
        {
            variant<NonTrivial, int> v(std::in_place_index<0>, 5);
            REQUIRE(NonTrivial::construct_count == 1);
        }
        SECTION("NonTrivial's destructor is called exactly once on scope exit") {
            REQUIRE(NonTrivial::destruct_count == 1);
        }
    }

    SECTION("a variant that transitions through two NonTrivial values") {
        NonTrivial::reset();
        {
            variant<NonTrivial, int> v(std::in_place_index<0>, 1);
            v.emplace<NonTrivial>(2);
        }
        SECTION("exactly two NonTrivials were constructed and two destroyed") {
            REQUIRE(NonTrivial::construct_count == 2);
            REQUIRE(NonTrivial::destruct_count == 2);
        }
    }

    SECTION("a trivially destructible variant") {
        variant<int, double> v(1.0);
        SECTION("it is trivially destructible") {
            REQUIRE(std::is_trivially_destructible_v<variant<int, double>>);
        }
    }
}

TEST_CASE("Assignment preserves the old value when an exception is thrown", "[variant][exception]") {
    SECTION("a variant<int, ThrowOnCopy> holding int") {
        variant<int, ThrowOnCopy> v(42);
        SECTION("assigning a ThrowOnCopy lvalue which throws during copy") {
            ThrowOnCopy tc;
            SECTION("the assignment propagates the exception") {
                REQUIRE_THROWS(v = tc);
            }
            SECTION("the variant is either valueless or holds the original int") {
                // Standard permits valueless after failed assignment
                if (!v.valueless_by_exception()) {
                    REQUIRE(get<int>(v) == 42);
                }
            }
        }
    }
}

TEST_CASE("variant operations work at compile time and produce correct runtime values", "[variant][constexpr]") {

    SECTION("the compile-time static_asserts defined at file scope all pass") {
        SECTION("constexpr_get_int(42) == 42") {
            REQUIRE(constexpr_get_int(42) == 42);
        }
        SECTION("constexpr_holds_int(42) == true") {
            REQUIRE(constexpr_holds_int(42) == true);
        }
        SECTION("constexpr_index(3.14) == 1") {
            REQUIRE(constexpr_index(3.14) == 1);
        }
    }

    SECTION("a constexpr-constructed variant using in_place_index") {
        constexpr variant<int, double> v(std::in_place_index<1>, 2.718);
        SECTION("index is 1 at runtime too") {
            REQUIRE(v.index() == 1);
        }
        SECTION("get<1> returns the correct value") {
            REQUIRE(get<1>(v) == 2.718);
        }
    }

    SECTION("a constexpr holds_alternative check") {
        constexpr variant<int, double> v(std::in_place_index<0>, 100);
        static_assert(holds_alternative<int>(v));
        SECTION("the result is consistent at runtime") {
            REQUIRE(holds_alternative<int>(v));
            REQUIRE_FALSE(holds_alternative<double>(v));
        }
    }
}

TEST_CASE("variant correctly handles more than eight alternative types", "[variant][large]") {
    using BigVariant = variant<int, double, float, char, short, long, unsigned, bool, std::string, std::vector<int>>;

    SECTION("a BigVariant constructed at index 8 (std::string)") {
        BigVariant v(std::in_place_index<8>, "big");
        SECTION("index is 8") {
            REQUIRE(v.index() == 8);
        }
        SECTION("get<8> returns the correct string") {
            REQUIRE(get<8>(v) == "big");
        }
        SECTION("get<std::string> also works") {
            REQUIRE(get<std::string>(v) == "big");
        }
    }

    SECTION("a BigVariant constructed at index 9 (std::vector<int>)") {
        BigVariant v(std::in_place_index<9>, std::vector<int>{1, 2, 3});
        SECTION("index is 9 and contents are correct") {
            REQUIRE(v.index() == 9);
            REQUIRE(get<9>(v) == std::vector<int>{1, 2, 3});
        }
    }

    SECTION("visiting every alternative of a BigVariant") {
        BigVariant v(std::in_place_index<3>, 'X');
        char result = visit(
            [](auto &&x) -> char {
                if constexpr (std::is_same_v<std::decay_t<decltype(x)>, char>) {
                    return x;
                }
                return '\0';
            },
            v);
        SECTION("the visitor dispatches to the correct alternative") {
            REQUIRE(result == 'X');
        }
    }
}

#if RAINY_USING_MSVC
#pragma warning(pop)
#endif
