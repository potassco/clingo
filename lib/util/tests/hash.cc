#include "clingo/util/hash.hh"
#include "clingo/util/immutable_array.hh"
#include "clingo/util/immutable_value.hh"
#include "clingo/util/small_vector.hh"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace CppClingo::Util::Test {

// NOLINTBEGIN(readability-magic-numbers)

TEST_CASE("value_hash", "[base]") {
    SECTION("contiguous ranges hash alike") {
        auto vec = std::vector<int>{1, 2, 3};
        auto arr = std::array<int, 3>{1, 2, 3};
        auto small = small_vector<int, 2>{};
        for (auto x : vec) {
            small.push_back(x);
        }
        auto imm = make_immutable_array<int>(1, 2, 3);
        auto h = value_hash(vec);
        REQUIRE(h == value_hash(std::span{vec}));
        REQUIRE(h == value_hash(arr));
        REQUIRE(h == value_hash(small));
        REQUIRE(h == value_hash(imm));
        REQUIRE(h == value_hash_combine(1, 2, 3));
        REQUIRE(value_hash(std::vector<int>{}) == 0);
    }
    SECTION("long ranges fold like short ones") {
        auto vec = std::vector<int>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
        REQUIRE(value_hash(vec) == value_hash_combine(1, 2, 3, 4, 5, 6, 7, 8, 9, 10));
    }
    SECTION("strings are hashed as a whole") {
        auto str = std::string{"abc"};
        auto h = value_hash(std::string_view{str});
        REQUIRE(value_hash(str) == h);
        REQUIRE(value_hash("abc") == h);
        REQUIRE(value_hash(str.c_str()) == h);
    }
    SECTION("pointer-like objects hash their values") {
        int x = 42;
        auto h = value_hash(x);
        auto opt = std::optional<int>{42};
        auto uptr = std::make_unique<int>(42);
        auto imm = immutable_value<int>{42};
        REQUIRE(value_hash(&x) == h);
        REQUIRE(value_hash(opt) == h);
        REQUIRE(value_hash(uptr) == h);
        REQUIRE(value_hash(imm) == h);
        REQUIRE(value_hash(static_cast<int *>(nullptr)) == 0);
        REQUIRE(value_hash(std::optional<int>{}) == 0);
        REQUIRE(value_hash(immutable_value<int>{}) == 0);
    }
    SECTION("ranges of pointers hash their values") {
        int a = 1;
        int b = 2;
        REQUIRE(value_hash(std::vector<int *>{&a, &b}) == value_hash(std::vector<int>{1, 2}));
    }
}

TEST_CASE("value_equal_to", "[base]") {
    auto eq = value_equal_to{};
    SECTION("pointer-like objects compare their values") {
        int a = 1;
        int b = 1;
        int c = 2;
        REQUIRE(eq(&a, &b));
        REQUIRE(!eq(&a, &c));
        REQUIRE(!eq(&a, static_cast<int *>(nullptr)));
        REQUIRE(eq(static_cast<int *>(nullptr), static_cast<int *>(nullptr)));
        REQUIRE(eq(std::optional<int>{1}, std::optional<int>{1}));
        REQUIRE(!eq(std::optional<int>{1}, std::optional<int>{}));
        REQUIRE(eq(std::optional<int>{}, std::optional<int>{}));
        REQUIRE(eq(std::make_unique<int>(1), std::make_unique<int>(1)));
        REQUIRE(eq(immutable_value<int>{1}, immutable_value<int>{1}));
    }
    SECTION("ranges compare element-wise") {
        int a = 1;
        int b = 1;
        auto x = std::vector<int *>{&a};
        auto y = small_vector<int *, 1>{};
        y.push_back(&b);
        REQUIRE(eq(x, y));
        REQUIRE(eq(std::span{x}, x));
        REQUIRE(!eq(std::vector<int>{1}, std::vector<int>{1, 2}));
    }
    SECTION("strings compare by value") {
        auto s = std::string{"abc"};
        REQUIRE(eq("abc", s.c_str()));
        REQUIRE(eq(s, std::string_view{"abc"}));
    }
}

// NOLINTEND(readability-magic-numbers)

} // namespace CppClingo::Util::Test
