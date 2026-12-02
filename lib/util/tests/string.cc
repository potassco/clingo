#include <clingo/util/graph.hh>
#include <clingo/util/string.hh>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace CppClingo::Util::Test {

namespace {

auto unquoted(std::string_view str, bool fstring = false) -> std::string {
    auto res = std::string{};
    unquote(str, std::back_inserter(res), fstring);
    return res;
}

} // namespace

// NOLINTBEGIN(readability-magic-numbers)

TEST_CASE("unquote", "[base]") {
    SECTION("escapes") {
        REQUIRE(unquoted(R"(a\nb\tc\rd\\e\"f)") == "a\nb\tc\rd\\e\"f");
        REQUIRE_THROWS_AS(unquoted(R"(\x)"), std::runtime_error);
        REQUIRE_THROWS_AS(unquoted(R"(a\)"), std::runtime_error);
    }
    SECTION("unicode") {
        REQUIRE(unquoted(R"(\u{41})") == "A");
        REQUIRE(unquoted(R"(\u{e9})") == "\xC3\xA9");
        REQUIRE(unquoted(R"(\u{20AC})") == "\xE2\x82\xAC");
        REQUIRE(unquoted(R"(\u{1F600}!)") == "\xF0\x9F\x98\x80!");
        REQUIRE_THROWS_AS(unquoted(R"(\u{110000})"), std::invalid_argument);
        REQUIRE_THROWS_AS(unquoted(R"(\u{D800})"), std::invalid_argument);
        REQUIRE_THROWS_AS(unquoted(R"(\u{1000000})"), std::runtime_error);
        REQUIRE_THROWS_AS(unquoted(R"(\u{})"), std::runtime_error);
        REQUIRE_THROWS_AS(unquoted(R"(\u{41)"), std::runtime_error);
        REQUIRE_THROWS_AS(unquoted(R"(\u41)"), std::runtime_error);
        REQUIRE_THROWS_AS(unquoted(R"(\u{4G})"), std::invalid_argument);
    }
    SECTION("format strings") {
        REQUIRE(unquoted("a{{b}}c", true) == "a{b}c");
        REQUIRE(unquoted("a{b", false) == "a{b");
        REQUIRE_THROWS_AS(unquoted("a{b", true), std::runtime_error);
        REQUIRE_THROWS_AS(unquoted("a}", true), std::runtime_error);
    }
    SECTION("pointer output") {
        auto buf = std::array<char, 8>{};
        auto *end = unquote(R"(\u{e9}x)", buf.data());
        REQUIRE(std::string_view{buf.data(), end} == "\xC3\xA9x");
    }
}

TEST_CASE("utf8", "[base]") {
    SECTION("length") {
        REQUIRE(utf8_length("") == 0);
        REQUIRE(utf8_length("abc") == 3);
        REQUIRE(utf8_length("\u00e4b") == 2);
        REQUIRE(utf8_length("\u3042\U0001F600") == 2);
    }
    SECTION("encode") {
        auto res = std::string{};
        auto out = std::back_inserter(res);
        encode_utf8(0x41, out);
        encode_utf8(0xE4, out);
        encode_utf8(0x3042, out);
        encode_utf8(0x1F600, out);
        REQUIRE(res == "A\u00e4\u3042\U0001F600");
        REQUIRE_THROWS_AS(encode_utf8(0xD800, out), std::invalid_argument);
        REQUIRE_THROWS_AS(encode_utf8(0x110000, out), std::invalid_argument);
    }
}

TEST_CASE("graph", "[base]") {
    auto graph = Graph{};
    auto sccs = std::vector<Graph::IdVec>{};
    auto collect = [&](auto const &scc) {
        auto sorted = scc;
        std::ranges::sort(sorted);
        sccs.emplace_back(std::move(sorted));
    };
    // 0 -> 1 <-> 2 -> 3, 4 isolated
    graph.add_edge(0, 1);
    graph.add_edge(1, 2);
    graph.add_edge(2, 1);
    graph.add_edge(2, 3);
    graph.ensure_size(5);
    graph.tarjan(collect);
    REQUIRE(sccs == std::vector<Graph::IdVec>{{3}, {1, 2}, {0}, {4}});
    REQUIRE(!graph.has_loop(1));
    SECTION("rerun after extending") {
        sccs.clear();
        graph.add_edge(3, 0);
        graph.add_edge(4, 4);
        graph.tarjan(collect);
        REQUIRE(sccs == std::vector<Graph::IdVec>{{0, 1, 2, 3}, {4}});
        REQUIRE(graph.has_loop(4));
    }
}

// NOLINTEND(readability-magic-numbers)

} // namespace CppClingo::Util::Test
