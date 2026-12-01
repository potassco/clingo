#include <clingo/util/immutable_array.hh>
#include <clingo/util/result.hh>

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace CppClingo::Util::Test {

// NOLINTBEGIN(readability-magic-numbers)

TEST_CASE("result_vec", "[base]") {
    auto src = std::vector<int>{1, 2, 3, 4};

    SECTION("sources") {
        auto arr = immutable_array<int>{1, 2};
        static_assert(std::is_same_v<decltype(ResultVec{src}), ResultVec<int>>);
        static_assert(std::is_same_v<decltype(ResultVec{arr}), ResultVec<int>>);
        static_assert(std::is_same_v<decltype(ResultVec{std::span{src}}), ResultVec<int>>);
        // temporary containers would leave a dangling view
        static_assert(!std::is_constructible_v<ResultVec<int>, std::vector<int>>);
        static_assert(std::is_constructible_v<ResultVec<int>, std::vector<int> &>);
        REQUIRE(ResultVec{arr}.value().size() == 2);
    }
    SECTION("unchanged") {
        auto res = ResultVec{src};
        for (auto const &x : src) {
            res.update(x == 0 ? std::optional{x} : std::nullopt);
        }
        REQUIRE(res.complete());
        REQUIRE(!res.has_value());
        auto val = std::move(res).value();
        REQUIRE(val == src);
    }
    SECTION("changed") {
        auto res = ResultVec{src};
        res.keep();
        res.remove();
        res.replace(30);
        res.append(35);
        res.update(std::nullopt);
        REQUIRE(res.complete());
        REQUIRE(res.has_value());
        auto val = std::move(res).as_optional();
        REQUIRE(val == std::vector<int>{1, 30, 35, 4});
    }
    SECTION("keep_all") {
        auto res = ResultVec{src};
        res.replace(10);
        res.keep_all();
        auto val = std::move(res).value();
        REQUIRE(val == std::vector<int>{10, 2, 3, 4});
    }
    SECTION("replace_all") {
        auto res = ResultVec{src};
        res.keep();
        res.replace_all({7});
        REQUIRE(res.complete());
        auto val = std::move(res).value();
        REQUIRE(val == std::vector<int>{7});
    }
}

// NOLINTEND(readability-magic-numbers)

} // namespace CppClingo::Util::Test
