#include <clingo/control.hh>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>

#include "cbs.hh"

namespace Clingo::Test {

namespace {

struct Fixture {
    Library lib;
    Control ctl{lib};
    Base bse = ctl.base();
};

} // namespace

TEST_CASE_METHOD(Fixture, "incremental", "[cxx][incremental][simplify]") {
    ctl.parse_string(R"(
            d(1..3).
            p(X) :- not q(X), d(X), X!=1.
            q(X) :- not p(X), d(X), X!=3.)");
    ctl.ground();
    auto sp2 = parse_term(lib, "p(2)");
    auto lq1 = bse.get(parse_term(lib, "q(1)"))->literal();
    auto lq2 = bse.get(parse_term(lib, "q(2)"))->literal();
    auto lp2 = bse.get(sp2)->literal();
    auto lp3 = bse.get(parse_term(lib, "p(3)"))->literal();
    REQUIRE(!bse.is_fact(lq2));
    REQUIRE(!bse.is_fact(lp2));
    REQUIRE(bse.is_fact(lq1) != bse.is_fact(lp3));
    REQUIRE(ctl.solve().satisfiable());
    REQUIRE(bse.is_fact(lq1));
    REQUIRE(bse.is_fact(lp3));
    REQUIRE(!bse.is_fact(lq2));
    REQUIRE(!bse.is_fact(lp2));
    ctl.parse_string("#program x. :- p(2).");
    ctl.ground({{"x", {}}});
    REQUIRE(ctl.solve().satisfiable());
    auto bp = bse.get(std::pair{"p", 1});
    auto bq = bse.get(std::pair{"q", 1});
    REQUIRE(bp->size() == 1);
    REQUIRE(bq->size() == 2);
    REQUIRE(!bse.contains(sp2));
}

TEST_CASE_METHOD(Fixture, "incremental finalize", "[cxx][incremental][simplify]") {
    // only finalizing the search simplifies the program
    ctl.parse_string("a :- not b. b :- not a. :- b.");
    ctl.ground();
    // NOTE: b is false and removed from the domain during simplification
    auto sb = parse_term(lib, "b");
    REQUIRE(bse.contains(sb));
    enum class Finalize : uint8_t { none, get, cancel };
    auto finalize = GENERATE(Finalize::none, Finalize::get, Finalize::cancel);
    auto models = size_t{0};
    {
        auto hnd = ctl.start_solve();
        for ([[maybe_unused]] auto const &mdl : hnd) {
            ++models;
        }
        if (finalize == Finalize::get) {
            REQUIRE(hnd.get().satisfiable());
        } else if (finalize == Finalize::cancel) {
            hnd.cancel();
        }
    }
    REQUIRE(models == 1);
    REQUIRE(bse.contains(sb) == (finalize == Finalize::none));
}

TEST_CASE_METHOD(Fixture, "incremental solver facts", "[cxx][incremental][simplify]") {
    // the choice atom is not a fact of the program but derived by the solver
    ctl.parse_string("{a}. :- not a.");
    ctl.ground();
    auto la = bse.get(parse_term(lib, "a"))->literal();
    REQUIRE(!bse.is_fact(la));
    {
        auto hnd = ctl.start_solve();
        auto it = hnd.begin();
        REQUIRE(it != hnd.end());
        // NOTE: the solver is not inspected during the search
        REQUIRE(!bse.is_fact(la));
    }
    // NOTE: a cancelled search (here paused at a model in yield mode) does not
    // leave the solver in a known state
    REQUIRE(!bse.is_fact(la));
    REQUIRE(ctl.start_solve({}, SolveFlags::empty).get().satisfiable());
    // NOTE: the solver is inspected once the search has finished
    REQUIRE(bse.is_fact(la));
    ctl.parse_string("#program p. b.");
    ctl.ground({{"p", {}}});
    REQUIRE(bse.is_fact(la));
}

TEST_CASE("incremental fact heads", "[cxx][incremental]") {
    // NOTE: facts share one atom, which is defined in the step of the first
    // fact and must not be redefined in later steps
    auto [rules, expected] = GENERATE(table<char const *, MV>({
        {"a. { a } 1.", {{"a", "d"}}},
        {"a. 1 { a; b }.", {{"a", "b", "d"}, {"a", "d"}}},
        {"a. #sum { 1: a; 1: b } 1.", {{"a", "b", "d"}, {"a", "d"}}},
        {"{ b }. a. a: b | c.", {{"a", "b", "d"}, {"a", "c", "d"}}},
        {"{ b }. a. a: b | a: not b.", {{"a", "b", "d"}, {"a", "d"}}},
        {"{ b }. a. a: b | c: not b | e.", {{"a", "b", "d"}, {"a", "c", "d"}, {"a", "d", "e"}}},
    }));
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("d.");
    ctl.ground();
    REQUIRE(ctl.solve().satisfiable());
    ctl.parse_string(std::string{"#program p. "} + rules);
    ctl.ground({{"p", {}}});
    auto models = MV{};
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == expected);
}

TEST_CASE("incremental solver facts error", "[cxx][incremental][simplify][error]") {
    // the solver is not inspected after a failed search
    // NOTE: with several threads, clasp resets the master solver if its
    // thread fails, which happens in some of the runs
    class Throw : public SolveEventHandler {
      private:
        auto do_model([[maybe_unused]] Model model) -> bool override { throw std::runtime_error{"model"}; }
    };
    auto lib = Library{};
    for (auto i = 0; i < 20; ++i) {
        auto ctl = Control{lib, {"0", "--parallel-mode=2"}};
        ctl.parse_string("{a; b; c}. d :- a. :- not d.");
        ctl.ground();
        REQUIRE_THROWS(ctl.solve({}, Throw{}));
        auto bse = ctl.base();
        for (auto const *name : {"b", "c"}) {
            REQUIRE(!bse.is_fact(bse.get(parse_term(lib, name))->literal()));
        }
    }
}

TEST_CASE_METHOD(Fixture, "incremental minimize", "[cxx][incremental][simplify][minimize]") {
    auto solve_cfg = ctl.config()["solve"];
    solve_cfg["opt_mode"].value("optN");
    solve_cfg["models"].value("0");
    ctl.parse_string(R"(
        {a; b}.
        #minimize { 1: a; 2 : not b }.)");
    ctl.ground();
    auto models = MV{};
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == MV{{"b"}});
    REQUIRE(ctl.stats()["summary"]["costs"][0].value() == 0.0);
    ctl.parse_string("#program x. :- not a. :- not b.");
    ctl.ground({{"x", {}}});
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == MV{{"a", "b"}});
    REQUIRE(ctl.stats()["summary"]["costs"][0].value() == 1.0);
    ctl.parse_string("#program y. {c}. #minimize{ 1: b; 2 : not c }.");
    ctl.ground({{"y", {}}});
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == MV{{"a", "b", "c"}});
    REQUIRE(ctl.stats()["summary"]["costs"][0].value() == 1.0);
}

TEST_CASE_METHOD(Fixture, "incremental minimize tuples", "[cxx][incremental][minimize]") {
    // a tuple derived again in later steps counts once
    ctl.parse_string(R"(
        #program b(k).
        #external x(k). [true]
        :~ x(V), V<=k. [1@0,V])");
    for (auto k : {0, 1, 2, 3}) {
        ctl.ground({{"b", {Number(k)}}});
        REQUIRE(ctl.solve().satisfiable());
        REQUIRE(ctl.stats()["summary"]["costs"][0].value() == k + 1);
    }
}

TEST_CASE_METHOD(Fixture, "incremental projection", "[cxx][incremental][project]") {
    // the projection x(*) is shared by all steps and has to be renewed in each
    // step to accommodate the externals added in later steps
    ctl.config()["solve"]["models"].value("0");
    ctl.parse_string(R"(
        #program b(k).
        #external x(k) : k<2.
        #external x(k) : k=2. [true]
        { q(k) } :- x(_), k>0.)");
    auto models = MV{};
    ctl.ground({{"b", {Number(0)}}});
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == MV{{}});
    ctl.ground({{"b", {Number(1)}}});
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == MV{{}});
    ctl.ground({{"b", {Number(2)}}});
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    std::ranges::sort(models);
    REQUIRE(models == MV{{"q(2)", "x(2)"}, {"x(2)"}});
}

} // namespace Clingo::Test
