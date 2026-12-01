#include <clingo/util/immutable_array.hh>
#include <clingo/util/immutable_value.hh>

#include <catch2/catch_test_macros.hpp>

#include <compare>
#include <vector>

namespace CppClingo::Util::Test {

TEST_CASE("immutable_value") {
    auto empty = immutable_value<int>{};
    auto one = make_immutable<int>(1);
    auto two = make_immutable<int>(2);

    SECTION("access") {
        REQUIRE(!empty.has_value());
        REQUIRE(one.has_value());
        REQUIRE(*one == 1);
        auto copy = one;
        REQUIRE(*copy == 1);
        auto moved = std::move(copy);
        REQUIRE(*moved == 1);
        REQUIRE(!copy.has_value()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    }

    SECTION("equality") {
        REQUIRE(one == make_immutable<int>(1));
        REQUIRE(one != two);
        REQUIRE(empty == immutable_value<int>{});
        REQUIRE(empty != one);
        REQUIRE(one != empty);
    }

    SECTION("ordering") {
        REQUIRE(one < two);
        REQUIRE(two > one);
        REQUIRE(std::is_eq(one <=> make_immutable<int>(1)));
        REQUIRE(empty < one);
        REQUIRE(one > empty);
        REQUIRE(std::is_eq(empty <=> immutable_value<int>{}));
    }
}

TEST_CASE("immutable_array") {
    auto empty = immutable_array<int>{};
    auto vec = std::vector<int>{1, 2, 3};
    auto arr = immutable_array<int>{std::move(vec)};

    SECTION("access") {
        REQUIRE(empty.empty());
        REQUIRE(empty.size() == 0); // NOLINT(readability-container-size-empty)
        REQUIRE(empty.begin() == empty.end());
        REQUIRE(immutable_array<int>{std::vector<int>{}}.empty());
        REQUIRE(arr.size() == 3);
        REQUIRE(arr[1] == 2);
        REQUIRE(std::vector<int>(arr.begin(), arr.end()) == std::vector<int>{1, 2, 3});
    }
    SECTION("compare") {
        REQUIRE(empty == immutable_array<int>{}); // NOLINT(readability-container-size-empty)
        REQUIRE(arr == immutable_array<int>{1, 2, 3});
        REQUIRE(arr != empty);
        REQUIRE(empty < arr);
        REQUIRE(arr < immutable_array<int>{1, 3});
    }
    SECTION("swap") {
        swap(arr, empty);
        REQUIRE(arr.empty());
        REQUIRE(empty.size() == 3);
    }
}

} // namespace CppClingo::Util::Test
