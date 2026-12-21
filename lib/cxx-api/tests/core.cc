#include <clingo/core.hh>

#include <clingo/control.hh>
#include <clingo/symbol.hh>

#include <catch2/catch_test_macros.hpp>

#include "cbs.hh"

#include <span>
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
    auto locs = std::vector<std::string>{};
    auto notes = std::vector<std::string>{};
    auto logger = Logger{[&](Message const &msg) {
        msgs.emplace_back(msg.code, msg.text);
        locs.emplace_back(msg.location != nullptr ? msg.location->to_string() : "");
        for (auto const &note : msg.notes) {
            notes.emplace_back((note.location != nullptr ? note.location->to_string() : "") + ": " +
                               std::string{note.text});
        }
    }};
    auto codes = [&] {
        auto res = std::vector<MessageCode>{};
        for (auto const &[code, msg] : msgs) {
            res.emplace_back(code);
        }
        return res;
    };
    SECTION("output") {
        REQUIRE(logger.limit() == Logger::default_limit);
        auto ctl = Control{lib, {}, &logger};
        ctl.parse_string("p(1/0). q :- r.");
        ctl.ground();
        REQUIRE(codes() == std::vector{MessageCode::operation_undefined, MessageCode::atom_undefined});
        // the control object exposes the logger it was given
        REQUIRE(c_cast(ctl.logger()) == c_cast(logger));
        ctl.logger().log(MessageCode::warn, "custom");
        REQUIRE(msgs.back() == std::pair{MessageCode::warn, std::string{"custom"}});
        REQUIRE(locs.back().empty());
    }
    SECTION("location") {
        // the output function receives the location separately from the text
        auto ctl = Control{lib, {}, &logger};
        ctl.parse_string("p(1/0).");
        ctl.ground();
        REQUIRE(msgs == decltype(msgs){{MessageCode::operation_undefined, "operation undefined:\n  1/0\n"}});
        REQUIRE(locs == std::vector<std::string>{"<string>:1:3-6"});
        auto pos = Position{lib, "f.lp", 2, 1};
        auto loc = Location{pos, pos};
        logger.print(MessageCode::error, "custom", &loc);
        REQUIRE(locs.back() == "f.lp:2:1-1");
    }
    SECTION("notes") {
        // notes are passed to the output function together with their message
        auto ctl = Control{lib, {}, &logger};
        ctl.parse_string("#const a=1.\n#const a=2.");
        REQUIRE_THROWS(ctl.ground());
        REQUIRE(msgs == decltype(msgs){{MessageCode::error, "redefinition of constant:\n  #const a=2. [default]"}});
        REQUIRE(notes == std::vector<std::string>{"<string>:1:1-12: previous definition:\n  #const a=1. [default]"});
        // notes can be passed to the logger and keep their order
        notes.clear();
        auto pos = Position{lib, "f.lp", 2, 1};
        auto loc = Location{pos, pos};
        auto custom = std::vector<Note>{{"first", &loc}, {"second", nullptr}};
        logger.print(MessageCode::warn, "custom", nullptr, custom);
        REQUIRE(notes == std::vector<std::string>{"f.lp:2:1-1: first", ": second"});
        // messages can be forwarded as they are
        notes.clear();
        auto forward = Logger{[&](Message const &msg) { logger.print(msg); }};
        forward.log(MessageCode::warn, "forwarded", &loc, custom);
        REQUIRE(msgs.back() == std::pair{MessageCode::warn, std::string{"forwarded"}});
        REQUIRE(locs.back() == "f.lp:2:1-1");
        REQUIRE(notes == std::vector<std::string>{"f.lp:2:1-1: first", ": second"});
    }
    SECTION("filter") {
        logger.enable(MessageCode::operation_undefined, false);
        REQUIRE(!logger.enabled(MessageCode::operation_undefined));
        auto ctl = Control{lib, {}, &logger};
        ctl.parse_string("p(1/0). q :- r.");
        ctl.ground();
        REQUIRE(codes() == std::vector{MessageCode::atom_undefined});
    }
    SECTION("shared") {
        // loggers passed to several objects share their limit and settings
        logger.limit(2);
        auto ctl_a = Control{lib, {}, &logger};
        auto ctl_b = Control{lib, {"-W", "no-atom-undefined"}, &logger};
        REQUIRE(!logger.enabled(MessageCode::atom_undefined));
        ctl_a.parse_string("p(1/0).");
        ctl_a.ground();
        ctl_b.parse_string("p(1/0). q(2/0).");
        ctl_b.ground();
        REQUIRE(codes() == std::vector{MessageCode::operation_undefined, MessageCode::operation_undefined});
        REQUIRE(!logger.check(MessageCode::warn));
        // errors are always reported
        logger.log(MessageCode::error, "error");
        REQUIRE(msgs.size() == 3);
    }
    SECTION("options") {
        auto ctl = Control{lib, {"--message-limit=3", "--log-level=debug"}, &logger};
        REQUIRE(logger.limit() == 3);
        REQUIRE(logger.level() == MessageCode::debug);
        REQUIRE(logger.enabled(MessageCode::debug));
    }
    SECTION("failed options") {
        // failing options leave the logger untouched
        for (auto const &opts : {
                 std::vector<std::string_view>{"--message-limit=3", "-W", "none", "--log-level=error", "--bogus"},
                 std::vector<std::string_view>{"--message-limit=-1"},
             }) {
            REQUIRE_THROWS(Control{lib, opts, &logger});
            REQUIRE(logger.limit() == Logger::default_limit);
            REQUIRE(logger.level() == MessageCode::info);
            REQUIRE(logger.enabled(MessageCode::atom_undefined));
        }
    }
    SECTION("stderr") {
        // nullptr selects the stderr logger and not the internal constructor
        auto err = Logger{nullptr, 0};
        REQUIRE(c_cast(err) != nullptr);
        REQUIRE(err.limit() == 0);
        REQUIRE(err.check(MessageCode::warn));
    }
    SECTION("level") {
        logger.level(MessageCode::warn);
        REQUIRE(logger.level() == MessageCode::warn);
        logger.log(MessageCode::info, "dropped");
        logger.log(MessageCode::warn, "reported");
        REQUIRE(codes() == std::vector{MessageCode::warn});
    }
    SECTION("default") {
        // a control object without logger creates its own
        auto ctl = Control{lib, {"--message-limit=0", "-W", "none"}};
        auto own = ctl.logger();
        REQUIRE(c_cast(own) == c_cast(ctl.logger()));
        REQUIRE(own.limit() == 0);
        REQUIRE(!own.enabled(MessageCode::atom_undefined));
        REQUIRE(logger.limit() == Logger::default_limit);
        REQUIRE(Logger{0}.limit() == 0);
    }
    SECTION("error") {
        // parse functions borrow the logger
        REQUIRE_THROWS_AS(parse_term(lib, "f(", &logger), std::runtime_error);
        REQUIRE(codes() == std::vector{MessageCode::error});
    }
    SECTION("nested") {
        // the output function may use the logger again
        auto nested = Logger{[&](Message const &msg) {
            msgs.emplace_back(msg.code, msg.text);
            if (msg.code == MessageCode::warn) {
                logger.log(MessageCode::info, "nested");
            }
        }};
        nested.log(MessageCode::warn, "outer");
        REQUIRE(codes() == std::vector{MessageCode::warn, MessageCode::info});
    }
}

} // namespace Clingo::Test
