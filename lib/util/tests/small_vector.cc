#include "clingo/util/small_vector.hh"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <iterator>
#include <string>

namespace CppClingo::Util::Test {

// NOLINTBEGIN(readability-magic-numbers)

TEST_CASE("small_vector capacity", "[base]") {
    SECTION("small state: capacity is N and holds N elements without allocating") {
        small_vector<int, 4> v;
        REQUIRE(v.empty());
        REQUIRE(v.capacity() == 4);
        REQUIRE(v.capacity() >= v.size());

        auto const *buffer = v.data();
        for (int i = 0; i < 4; ++i) {
            v.push_back(i);
            REQUIRE(v.capacity() >= v.size());
        }
        REQUIRE(v.size() == 4);
        REQUIRE(v.capacity() == 4);
        REQUIRE(v.data() == buffer);
    }

    SECTION("large state: capacity reflects the requested reserve") {
        small_vector<int> v;
        v.reserve(100);
        REQUIRE(v.capacity() >= 100);
        REQUIRE(v.capacity() >= v.size());
        REQUIRE(v.empty());
    }

    SECTION("capacity() >= size() across the small -> large crossover") {
        small_vector<int> v;
        for (int i = 0; i < 64; ++i) {
            v.push_back(i);
            REQUIRE(v.capacity() >= v.size());
        }
        REQUIRE(v.size() == 64);
        REQUIRE(v.capacity() >= 64);
    }
}

TEST_CASE("small_vector reserve prevents reallocation", "[base]") {
    constexpr std::size_t count = 100;

    small_vector<int> v;
    v.reserve(count);
    auto const *reserved = v.data();

    for (std::size_t i = 0; i < count; ++i) {
        v.push_back(static_cast<int>(i));
    }

    REQUIRE(v.size() == count);
    REQUIRE(v.data() == reserved);
    REQUIRE(v.capacity() >= count);

    for (std::size_t i = 0; i < count; ++i) {
        REQUIRE(std::cmp_equal(v[i], i));
    }
}

TEST_CASE("small_vector modification", "[base]") {
    SECTION("resize grows and shrinks") {
        small_vector<int, 2> v;
        v.push_back(1);
        v.resize(4);
        REQUIRE(v.size() == 4);
        REQUIRE(v[0] == 1);
        REQUIRE(v[3] == 0);
        v.resize(1);
        REQUIRE(v.size() == 1);
        REQUIRE(v[0] == 1);
    }
    SECTION("erasing a range returns the element after it") {
        for (int n : {4, 8}) {
            small_vector<int, 4> v;
            for (int i = 0; i < n; ++i) {
                v.push_back(i);
            }
            auto *it = v.erase(std::ranges::next(v.begin(), 1), std::ranges::next(v.begin(), 3));
            REQUIRE(it == std::ranges::next(v.begin(), 1));
            REQUIRE(*it == 3);
            REQUIRE(v.size() == static_cast<size_t>(n - 2));
        }
    }
    SECTION("appending an element of the vector while growing") {
        small_vector<std::string, 2> v;
        v.push_back(std::string(40, 'a'));
        v.push_back(std::string(40, 'b'));
        v.push_back(v[0]);
        v.emplace_back(v[1]);
        REQUIRE(v.size() == 4);
        REQUIRE(v[2] == std::string(40, 'a'));
        REQUIRE(v[3] == std::string(40, 'b'));
    }
    SECTION("inserting an element of the vector") {
        small_vector<std::string, 4> v;
        v.push_back(std::string(40, 'a'));
        v.push_back(std::string(40, 'b'));
        auto *it = v.emplace(v.begin(), v[1]);
        REQUIRE(it == v.begin());
        it = v.emplace(std::ranges::next(v.begin(), 1), v.back());
        REQUIRE(it == std::ranges::next(v.begin(), 1));
        it = v.emplace(std::ranges::next(v.begin(), 2), v[0]);
        REQUIRE(it == std::ranges::next(v.begin(), 2));
        REQUIRE(v.size() == 5);
        auto const a = std::string(40, 'a');
        auto const b = std::string(40, 'b');
        REQUIRE(v[0] == b);
        REQUIRE(v[1] == b);
        REQUIRE(v[2] == b);
        REQUIRE(v[3] == a);
        REQUIRE(v[4] == b);
    }
}

// NOLINTEND(readability-magic-numbers)

} // namespace CppClingo::Util::Test
