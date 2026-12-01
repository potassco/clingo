#include <clingo/util/record.hh>

#include <catch2/catch_test_macros.hpp>

#include <compare>
#include <cstdint>

namespace CppClingo::Util::Test {

namespace {

struct TestValue {
    TestValue(int &moves, int &copies) : moves{&moves}, copies{&copies} {}
    TestValue(TestValue const &x) : moves{x.moves}, copies{x.copies} { ++*copies; }
    TestValue(TestValue &&x) noexcept : moves{x.moves}, copies{x.copies} { ++*moves; }
    int *moves;
    int *copies;
};

constexpr auto a_val = Util::Record::AttributeName<1>{};

struct TestRecord : public Record::Base<TestRecord> {
  public:
    static constexpr auto attributes() { return Record::Attributes{a_val = &TestRecord::val}; }

    template <std::convertible_to<TestValue> T> explicit TestRecord(T &&val) : val{std::forward<T>(val)} {}

    TestValue val;
};

//! Tags of a record with scoped enumeration tags.
enum class PairTag : uint8_t { first, second };

constexpr auto a_first = Util::Record::AttributeName<PairTag::first>{};
constexpr auto a_second = Util::Record::AttributeName<PairTag::second>{};

struct PairRecord : public Record::Base<PairRecord> {
  public:
    static constexpr auto attributes() {
        return Record::Attributes{a_first = &PairRecord::first, a_second = &PairRecord::second};
    }

    PairRecord(int first, int second) : first{first}, second{second} {}

    int first;
    int second;
};

} // namespace

TEST_CASE("record with scoped enumeration tags") {
    auto x = PairRecord{1, 2};
    SECTION("update with attributes stored in variables") {
        // NOTE: bound attributes refer to their values, which have to outlive them
        auto three = 3;
        auto four = 4;
        auto first = a_first = three;
        auto second = a_second = four;
        auto y = x.update(first, second);
        REQUIRE(y.first == 3);
        REQUIRE(y.second == 4);
    }
    SECTION("compare and hash") {
        auto y = x.update(a_second = 3);
        REQUIRE(x.equal(x));
        REQUIRE(!x.equal(y));
        REQUIRE(x.compare(y) == std::strong_ordering::less);
        REQUIRE(x.hash() == PairRecord{1, 2}.hash());
    }
    SECTION("update and rewrite without arguments") {
        auto y = x.update();
        REQUIRE(x.equal(y));
        REQUIRE(!x.rewrite().has_value());
    }
}

TEST_CASE("record") {
    int moves = 0;
    int copies = 0;
    auto x = TestRecord(TestValue{moves, copies});
    REQUIRE(copies == 0);
    REQUIRE(moves == 1);
    std::ignore = x.update(a_val = TestValue{moves, copies});
    REQUIRE(copies == 0);
    REQUIRE(moves == 2);
}

} // namespace CppClingo::Util::Test
