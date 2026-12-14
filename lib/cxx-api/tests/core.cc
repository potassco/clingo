#include <clingo/core.hh>

#include <clingo/control.hh>
#include <clingo/symbol.hh>

#include <catch2/catch_test_macros.hpp>

#include "cbs.hh"

#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Clingo::Test {

TEST_CASE("core version", "[cxx][core][version]") {
    REQUIRE(version() >= std::tuple{6, 0, 0});
    REQUIRE(version() == std::tuple{Version::major, Version::minor, Version::revision});
}

TEST_CASE("core location", "[cxx][core][location]") {
    auto lib = Library{};
    auto a = Position{lib, "a.lp", 1, 1};
    auto b = Position{lib, "a.lp", 1, 2};
    auto positions = std::unordered_set<Position>{a, b, a};
    REQUIRE(positions.size() == 2);
    REQUIRE(std::hash<Position>{}(a) == a.hash());
    auto locations = std::unordered_set<Location>{Location{a, b}, Location{a, a}, Location{a, b}};
    REQUIRE(locations.size() == 2);
    REQUIRE(std::hash<Location>{}(Location{a, b}) == Location{a, b}.hash());
}

TEST_CASE("core logger", "[cxx][core][logger]") {
    auto lib = Library{};
    auto msgs = std::vector<std::pair<MessageCode, std::string>>{};
    auto checked = std::vector<MessageCode>{};
    auto log = [&](MessageCode code, std::string_view msg) { msgs.emplace_back(code, msg); };
    auto check = [&](MessageCode code) {
        checked.emplace_back(code);
        return code != MessageCode::operation_undefined;
    };
    SECTION("check") {
        // the check decides about messages before they are formatted
        auto ctl = Control{lib, {}, FunctionLogger::make(log, check)};
        ctl.parse_string("p(1/0). q :- r.");
        ctl.ground();
        REQUIRE(checked == std::vector{MessageCode::operation_undefined, MessageCode::atom_undefined});
        REQUIRE(msgs.size() == 1);
        REQUIRE(msgs.front().first == MessageCode::atom_undefined);
    }
    SECTION("default") {
        // without a check, all messages are reported
        auto ctl = Control{lib, {}, FunctionLogger::make(log)};
        ctl.parse_string("p(1/0). q :- r.");
        ctl.ground();
        REQUIRE(msgs.size() == 2);
    }
    SECTION("error") {
        // errors are reported without asking
        auto logger = FunctionLogger{log, check};
        REQUIRE_THROWS_AS(parse_term(lib, "f(", &logger), std::runtime_error);
        REQUIRE(checked.empty());
        REQUIRE(msgs.size() == 1);
        REQUIRE(msgs.front().first == MessageCode::error);
    }
}

} // namespace Clingo::Test
