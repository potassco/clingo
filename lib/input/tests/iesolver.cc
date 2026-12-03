#include "test.hh"

#include <clingo/input/rewrite/iesolver.hh>

#include <catch2/catch_test_macros.hpp>

namespace CppClingo::Input::Test {

// NOLINTBEGIN(readability-magic-numbers)

TEST_CASE("iesolver") {
    auto log = Logger{};
    auto &store = default_store();
    auto x = store.string_ref("x");
    auto y = store.string_ref("y");
    auto solver = IESolver{};

    SECTION("sat") {
        solver.add(IE{{{{3}, x}}, {5}});
        solver.add(IE{{{{-5}, x}}, {-17}});
        REQUIRE(solver.compute(log));
        REQUIRE(solver.domain().size() == 1);
        REQUIRE(solver.domain().front() == std::make_pair(x, IEInterval{Number{2}, Number{3}}));
    }
    SECTION("unsat") {
        auto solver = IESolver{};
        solver.add(IE{{{{3}, x}}, {5}});
        solver.add(IE{{{{-5}, x}}, {-9}});
        REQUIRE(!solver.compute(log));
        // the bounds are empty
        REQUIRE(solver.domain().at(x) == IEInterval{Number{2}, Number{1}});
    }
    SECTION("complex") {
        auto solver = IESolver{};
        solver.add(IE{{{{1}, x}}, {0}});
        solver.add(IE{{{{1}, x}, {{1}, y}}, {6}});
        solver.add(IE{{{{-1}, x}, {{-1}, y}}, {-6}});
        solver.add(IE{{{{-3}, x}, {{1}, y}}, {2}});
        solver.add(IE{{{{3}, x}, {{-1}, y}}, {-2}});
        REQUIRE(solver.compute(log));
        REQUIRE(solver.domain().size() == 2);
        REQUIRE(solver.domain().at(x) == IEInterval{Number{1}, Number{1}});
        REQUIRE(solver.domain().at(y) == IEInterval{Number{5}, Number{5}});
    }
    SECTION("simplify") {
        // x - x + 2 + y
        auto terms = IETermVec{{{1}, x}, {{2}, String{}}, {{1}, y}, {{-1}, x}};
        REQUIRE(simplify(terms) == 2);
        REQUIRE(terms == IETermVec{{{1}, y}});
    }
    SECTION("constant") {
        // 0 >= 1
        solver.add(IE{{{{1}, x}, {{-1}, x}}, {1}});
        REQUIRE(!solver.compute(log));
    }
    SECTION("terminate") {
        // X >= 0
        // X - Y >= 0
        // Y - X >= 1
        auto solver = IESolver{};
        solver.add(IE{{{{1}, x}}, {0}});
        solver.add(IE{{{{1}, x}, {{-1}, y}}, {0}});
        solver.add(IE{{{{-1}, x}, {{1}, y}}, {1}});
        REQUIRE(solver.compute(log));
        REQUIRE(solver.domain().at(x).value(IEInterval::Lower) > 0);
        REQUIRE(solver.domain().at(y).value(IEInterval::Lower) > 0);
        REQUIRE(!solver.domain().at(x).has_value(IEInterval::Upper));
        REQUIRE(!solver.domain().at(y).has_value(IEInterval::Upper));
    }
    SECTION("narrow cycle") {
        // 0 <= x, y <= 3, x - y >= 1, y - x >= 1
        solver.add(IE{{{{1}, x}}, {0}});
        solver.add(IE{{{{-1}, x}}, {-3}});
        solver.add(IE{{{{1}, y}}, {0}});
        solver.add(IE{{{{-1}, y}}, {-3}});
        solver.add(IE{{{{1}, x}, {{-1}, y}}, {1}});
        solver.add(IE{{{{-1}, x}, {{1}, y}}, {1}});
        REQUIRE(!solver.compute(log));
    }
    SECTION("unsat bounds") {
        // 1 <= x, y <= 2, x + y >= 6
        solver.add(IE{{{{1}, x}}, {1}});
        solver.add(IE{{{{-1}, x}}, {-2}});
        solver.add(IE{{{{1}, y}}, {1}});
        solver.add(IE{{{{-1}, y}}, {-2}});
        solver.add(IE{{{{1}, x}, {{1}, y}}, {6}});
        REQUIRE(!solver.compute(log));
        // the bounds of both variables are computed and empty
        REQUIRE(solver.domain().size() == 2);
        for (auto const &[var, dom] : solver.domain()) {
            REQUIRE(dom.has_value(IEInterval::Lower));
            REQUIRE(dom.has_value(IEInterval::Upper));
            REQUIRE(dom.value(IEInterval::Lower) > dom.value(IEInterval::Upper));
        }
    }
    SECTION("wide cycle") {
        // NOTE: the same inequalities over a wide range stop with valid but weaker bounds
        auto wide = Number{"1000000000000"};
        solver.add(IE{{{{1}, x}}, {0}});
        solver.add(IE{{{{-1}, x}}, -wide});
        solver.add(IE{{{{1}, y}}, {0}});
        solver.add(IE{{{{-1}, y}}, -wide});
        solver.add(IE{{{{1}, x}, {{-1}, y}}, {1}});
        solver.add(IE{{{{-1}, x}, {{1}, y}}, {1}});
        REQUIRE(solver.compute(log));
        REQUIRE(solver.domain().at(x).value(IEInterval::Lower) > 0);
        REQUIRE(solver.domain().at(x).value(IEInterval::Upper) < wide);
    }
};

// NOLINTEND(readability-magic-numbers)

} // namespace CppClingo::Input::Test
