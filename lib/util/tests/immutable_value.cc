#include <clingo/util/immutable_value.hh>

#include <catch2/catch_test_macros.hpp>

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
        REQUIRE((one <=> make_immutable<int>(1)) == 0);
        REQUIRE(empty < one);
        REQUIRE(one > empty);
        REQUIRE((empty <=> immutable_value<int>{}) == 0);
    }
}

} // namespace CppClingo::Util::Test
