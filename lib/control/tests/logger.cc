#include <clingo/control/grounder.hh>

#include <clingo/output/text.hh>
#include <clingo/util/sync.hh>

#include <catch2/catch_test_macros.hpp>

namespace CppClingo::Test {

TEST_CASE("logger_test") {
    auto store = make_symbol_store(true, false);
    using V = std::vector<std::string>;
    auto ground = [&](char const *str) {
        auto msgs = V{};
        auto opts = Input::RewriteOptions{};
        auto gopts = Control::GroundOptions{};
        auto log =
            Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
                msgs.emplace_back(Logger::format(code, msg, loc, notes));
            }};
        log.set_level(LogLevel::info);
        auto buf = Util::OutputBuffer{};
        auto out = Output::make_text_output(buf);
        Control::Grounder grd{log, *store, opts, gopts, *out};
        grd.parse(str);
        auto params = Input::ProgramParamVec{{store->string("base"), {}}};
        REQUIRE(grd.ground(params) == GroundResult::ok);
        return msgs;
    };
    SECTION("interval order") {
        // NOTE: an interval over a bound variable is only a check, so the atom is instantiated first
        auto msgs = V{};
        auto opts = Input::RewriteOptions{};
        auto gopts = Control::GroundOptions{};
        auto log =
            Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
                msgs.emplace_back(Logger::format(code, msg, loc, notes));
            }};
        log.set_level(LogLevel::debug);
        auto buf = Util::OutputBuffer{};
        auto out = Output::make_text_output(buf);
        Control::Grounder grd{log, *store, opts, gopts, *out};
        grd.parse("p(1). r(X) :- p(X), X=0..1000000000.");
        auto params = Input::ProgramParamVec{{store->string("base"), {}}};
        REQUIRE(grd.ground(params) == GroundResult::ok);
        REQUIRE(std::ranges::any_of(
            msgs, [](auto const &msg) { return msg.find("r(X_0) <- p(X_0) [a; 0]") != std::string::npos; }));
    }
    SECTION("term") {
        REQUIRE(ground("p(a). q(X*X) :- p(X).") == V{"<string>:1:9-10: info: number expected (got a)"});
        REQUIRE(ground("p(a). q(|X|) :- p(X).") == V{"<string>:1:10-11: info: number expected (got a)"});
        REQUIRE(ground("p(()). q(-X) :- p(X).") == V{"<string>:1:11-12: info: number or function expected (got ())"});
        REQUIRE(ground("p(a). q(~X) :- p(X).") == V{"<string>:1:10-11: info: number expected (got a)"});
        REQUIRE(ground("p(a). q(X+1) :- p(X).") == V{"<string>:1:9-10: info: number expected (got a)"});
        // interval bounds must be numbers
        REQUIRE(ground("d(a). p(X) :- d(Y), X=1..Y.") == V{"<string>:1:26-27: info: number expected (got a)"});
        REQUIRE(ground("d(a). p :- d(Y), 2=Y..3.") == V{"<string>:1:20-21: info: number expected (got a)"});
        // matching a term against a symbol it cannot evaluate to is no undefined operation
        REQUIRE(ground(R"(p("s"). p(a). q(X) :- p(-X).)").empty());
        REQUIRE(ground(R"(p(2). q :- p(X), -X="s".)").empty());
        // format strings report fields that cannot be formatted
        REQUIRE(ground(R"(p(a). q(f"<{X:d}|{X}>{{") :- p(X).)") ==
                V{"<string>:1:9-25: info: operation undefined:\n  f\"<{a:d}|{a}>{{\""});
        REQUIRE(ground(R"(p(a). q(f"{X+1}") :- p(X).)") == V{"<string>:1:12-13: info: number expected (got a)"});
    }
    SECTION("huge power") {
        // computing huge powers might not terminate, which is reported before
        REQUIRE(ground("#show. d(131073). x :- d(N), 2**N > 0.") ==
                V{"<string>:1:30-34: info: computing huge power:\n  2**131073"});
        REQUIRE(ground("#show. x :- (-2)**131073 < 0.") ==
                V{"<string>:1:13-25: info: computing huge power:\n  (-2)**131073"});
        REQUIRE(ground("#show. p(2**131073).") == V{"<string>:1:10-19: info: computing huge power:\n  2**131073"});
        REQUIRE(ground("#const n = 2**131073. #show. x :- n > 0.") ==
                V{"<string>:1:12-21: info: computing huge power:\n  2**131073"});
        REQUIRE(ground("#show. d(131072). x :- d(N), 2**N > 0.").empty());
    }
    SECTION("directive condition") {
        // conditions of directives are treated as true, which is reported once per statement
        REQUIRE(ground("{b(1..2)}. #project c(X): b(X). {c(1..2)}.") ==
                V{"<string>:1:12-32: info: condition is not a fact:\n  the condition of the #project directive is "
                  "treated as "
                  "true"});
        REQUIRE(
            ground("{b(1..2)}. #external c(X): b(X).") ==
            V{"<string>:1:12-33: info: condition is not a fact:\n  the condition of the #external directive is treated "
              "as true"});
        REQUIRE(ground("b(1..2). #project c(X): b(X). {c(1..2)}. #external d(X): b(X).").empty());
    }
    SECTION("external") {
        // undefined functions are reported once per literal
        class Callback : public Ground::ScriptCallback {
            auto do_callable(std::string_view name, size_t args) -> bool override { return name == "f" && args == 1; }
            void do_call([[maybe_unused]] Location const &loc, [[maybe_unused]] std::string_view name, SymbolSpan args,
                         SymbolVec &out) override {
                out.assign(args.begin(), args.end());
            }
        };
        auto msgs = V{};
        auto opts = Input::RewriteOptions{};
        auto gopts = Control::GroundOptions{};
        auto log =
            Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
                msgs.emplace_back(Logger::format(code, msg, loc, notes));
            }};
        auto buf = Util::OutputBuffer{};
        auto out = Output::make_text_output(buf);
        Control::Grounder grd{log, *store, opts, gopts, *out};
        grd.parse("p(1). p(2). q(@f(X)) :- p(X). r(@g(X)) :- p(X). s(@f).");
        auto params = Input::ProgramParamVec{{store->string("base"), {}}};
        auto cb = Callback{};
        REQUIRE(grd.ground(params, &cb) == GroundResult::ok);
        REQUIRE(msgs == V{"<string>:1:33-38: info: function not found `@g/1`",
                          "<string>:1:51-53: info: function not found `@f/0`"});
        REQUIRE(buf.view().starts_with("p(1).\np(2).\nq(1).\nq(2).\n#show"));
        // an argument failing to evaluate after a successful call yields no matches
        msgs.clear();
        auto buf_fail = Util::OutputBuffer{};
        auto out_fail = Output::make_text_output(buf_fail);
        Control::Grounder grd_fail{log, *store, opts, gopts, *out_fail};
        grd_fail.parse("d(1). d(a). q(Y) :- d(X), Y=@f(X+1).");
        REQUIRE(grd_fail.ground(params, &cb) == GroundResult::ok);
        REQUIRE(msgs == V{"<string>:1:32-33: info: number expected (got a)"});
        REQUIRE(buf_fail.view().starts_with("d(1).\nd(a).\nq(2).\n#show"));
    }
    SECTION("aggregate") {
        // head
        REQUIRE(ground("p(a). #sum { X: q(X): p(X) } >= 1.") == V{"<string>:1:14-15: info: number expected (got a)"});
        REQUIRE(ground("p(a). #count { : q(X): p(X) } >= 1.").empty());
        REQUIRE(ground("p(a). #min { X : q(X): p(X) } >= 1.").empty());
        // body
        REQUIRE(ground("p(a). x :- #sum { X: p(X) } >= 1.") == V{"<string>:1:19-20: info: number expected (got a)"});
        REQUIRE(ground("p(a). x :- #count { : p(X) } >= 1.").empty());
        REQUIRE(ground("p(-1). x :- #sum+ { X: p(X) } >= 1.") ==
                V{"<string>:1:21-22: info: non-negative number expected (got -1)"});
        REQUIRE(ground("p(a). x :- #min { X : p(X) } >= 1.").empty());
        // body without conditions
        REQUIRE(ground("p(a). x :- p(X), #sum { X } >= 1.") == V{"<string>:1:25-26: info: number expected (got a)"});
        REQUIRE(ground("p(-1). x :- p(X), #sum+ { X } >= 0.") ==
                V{"<string>:1:27-28: info: non-negative number expected (got -1)"});
        REQUIRE(ground("p(a). x :- p(X), #min { X } >= 1.").empty());
        // assign
        REQUIRE(ground("p(a). x(Y) :- Y = #sum { X: p(X) }.") == V{"<string>:1:26-27: info: number expected (got a)"});
        REQUIRE(ground("p(a). x(Y) :- Y = #count { : p(X) }.").empty());
        REQUIRE(ground("p(a). x(Y) :- Y = #min { X : p(X) }.").empty());
    }
    SECTION("stm") {
        REQUIRE(ground("p(1). #heuristic p(X). [1@2,snarf]") ==
                V{"<string>:1:29-34: info: unexpected heuristic modifier (got snarf)"});
        REQUIRE(ground("p(1). #heuristic p(X). [foo@2,true]") ==
                V{"<string>:1:25-28: info: number expected (got foo)"});
        REQUIRE(ground("p(1). #heuristic p(X). [1@bar,true]") ==
                V{"<string>:1:27-30: info: number expected (got bar)"});
        REQUIRE(ground("p(1). #heuristic p(X). [1,f(x)]") ==
                V{"<string>:1:27-31: info: unexpected heuristic modifier (got f(x))"});
        REQUIRE(ground("p(1). #heuristic p(X). [1,-level]") ==
                V{"<string>:1:27-33: info: unexpected heuristic modifier (got -level)"});
        REQUIRE(ground("p(1). #heuristic p(X). [1,2]") ==
                V{"<string>:1:27-28: info: unexpected heuristic modifier (got 2)"});
        REQUIRE(ground("#external a. [snarf]") == V{"<string>:1:15-20: info: unexpected external type (got snarf)"});
        REQUIRE(ground("#external a. [1]") == V{"<string>:1:15-16: info: unexpected external type (got 1)"});
        REQUIRE(ground("#external a. [-true]") == V{"<string>:1:15-20: info: unexpected external type (got -true)"});
        REQUIRE(ground("#external a. [\"true\"]") ==
                V{"<string>:1:15-21: info: unexpected external type (got \"true\")"});
        REQUIRE(ground("p(a). #minimize { X: p(X) }.") == V{"<string>:1:19-20: info: number expected (got a)"});
        REQUIRE(ground("p(a). #minimize { 1@X: p(X) }.") == V{"<string>:1:21-22: info: number expected (got a)"});
    }
    SECTION("disjunction") {
        // conditions must not depend positively on the atoms of their disjunction
        auto fail = [&](char const *str) {
            auto msgs = V{};
            auto opts = Input::RewriteOptions{};
            auto gopts = Control::GroundOptions{};
            auto log = Logger{
                [&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
                    msgs.emplace_back(Logger::format(code, msg, loc, notes));
                }};
            auto buf = Util::OutputBuffer{};
            auto out = Output::make_text_output(buf);
            Control::Grounder grd{log, *store, opts, gopts, *out};
            grd.parse(str);
            auto params = Input::ProgramParamVec{{store->string("base"), {}}};
            REQUIRE_THROWS_AS(grd.ground(params), ground_error);
            return msgs;
        };
        auto msg = std::string{"<string>:1:15-19: error: condition of disjunction element depends positively on "
                               "the disjunction:\n  p(1); q(1): p(1)"};
        REQUIRE(fail("p(1) | q(1) : p(1).") == V{msg});
        REQUIRE(fail("p(2) | p(Y) : p(Y).").size() == 1);
        REQUIRE(fail("a : b | x : y :- c. b :- a. c. { y }.").size() == 1);
        REQUIRE(fail("a : c | b. c :- x. x :- b.").size() == 1);
        // projected positions unify like fresh variables
        REQUIRE(fail("p(X) : r(X,_) | r(X,1) :- q(X). q(1).").size() == 1);
        REQUIRE(ground("p(X) : r(X,f(_),f(X)) | r(X,X,X) :- q(X). q(1).").empty());
        // each projected position is a different variable
        REQUIRE(
            std::ranges::any_of(fail("r(X,Y,Z) :- q(X,Y); d(Z). r(W,W,W) : r(W,f(W),W) | r(1,W,W) : p(W). "
                                     "r(1,2,2) | q(2,1) :- r(f(A),B,C). d(1)."),
                                [](auto const &msg) { return msg.find("depends positively") != std::string::npos; }));
        // negative dependencies and conditions from other components are fine
        REQUIRE(ground("a : c | b. c :- not a.").empty());
        REQUIRE(ground("a : not a | b.").empty());
        REQUIRE(ground("d(1..3). p(X) : d(X) | q.").empty());
    }
    // test fast cleanup here
    auto res = store->gc(true).value();
    REQUIRE(std::get<0>(res) == 0); // no owners
    REQUIRE(std::get<1>(res) == 0); // no symbols
}

TEST_CASE("grounder_recover") {
    // a program that fails to join is dropped and leaves the previous program unchanged
    auto store = make_symbol_store(true, false);
    using V = std::vector<std::string>;
    auto msgs = V{};
    auto opts = Input::RewriteOptions{};
    auto gopts = Control::GroundOptions{};
    auto log =
        Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
            msgs.emplace_back(Logger::format(code, msg, loc, notes));
        }};
    auto buf = Util::OutputBuffer{};
    auto out = Output::make_text_output(buf);
    auto grd = Control::Grounder{log, *store, opts, gopts, *out};
    auto params = Input::ProgramParamVec{{store->string("base"), {}}};
    grd.parse("#const n=1. #show. a(n).");
    REQUIRE(grd.ground(params) == GroundResult::ok);
    REQUIRE(buf.view() == "a(1).\n#show.\n");
    buf.reset();
    // facts and rules before and after the error are dropped, and so are new constants
    grd.parse("#const m=2. b(m). c :- b(m). d(X). e(m).");
    REQUIRE_THROWS_AS(grd.ground(params), rewrite_error);
    REQUIRE(msgs.size() == 1);
    msgs.clear();
    buf.reset();
    grd.parse("#program p(k). d(k,m). #program base. e(n).");
    params.emplace_back(store->string("p"), std::vector{SymbolStore::num(1)});
    REQUIRE(grd.ground(params) == GroundResult::ok);
    REQUIRE(msgs.empty());
    // the fact a(1) of the first step is not output again
    REQUIRE(buf.view() == "e(1).\nd(1,m).\n");
}

TEST_CASE("grounder_interrupt") {
    // an interrupted grounder cannot be used anymore
    auto store = make_symbol_store(true, false);
    auto opts = Input::RewriteOptions{};
    auto gopts = Control::GroundOptions{};
    auto log = Logger{[]([[maybe_unused]] MessageCode code, [[maybe_unused]] std::string_view msg,
                         [[maybe_unused]] Location const *loc, [[maybe_unused]] std::span<Note const> notes) {}};
    auto buf = Util::OutputBuffer{};
    auto out = Output::make_text_output(buf);
    auto grd = Control::Grounder{log, *store, opts, gopts, *out};
    auto params = Input::ProgramParamVec{{store->string("base"), {}}};
    grd.parse("p(0). p(X+1) :- p(X).");
    auto stop = Util::StopFlag{};
    stop.request_stop();
    REQUIRE(grd.ground(params, nullptr, &stop) == GroundResult::interrupted);
    // the symbols of the stopped step can still be collected
    REQUIRE(store->gc(false).has_value());
    REQUIRE_THROWS_AS(grd.ground(params), std::logic_error);
    REQUIRE_THROWS_AS(grd.check_usable(), std::logic_error);
    // further input is rejected, too
    REQUIRE_THROWS_AS(grd.parse("q."), std::logic_error);
    REQUIRE_THROWS_AS(grd.join(Input::UnprocessedProgram{}), std::logic_error);
    REQUIRE_THROWS_AS(grd.add_const(store->string_ref("c"), SymbolStore::num_ref(1)), std::logic_error);
    REQUIRE_THROWS_AS(grd.show(Input::SharedSig{store->string("p"), 1, false}), std::logic_error);
}

TEST_CASE("grounder_unsat_input") {
    // input after the program became unsatisfiable is ignored without parsing
    auto store = make_symbol_store(true, false);
    auto opts = Input::RewriteOptions{};
    auto gopts = Control::GroundOptions{};
    auto msgs = std::vector<std::string>{};
    auto log =
        Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
            msgs.emplace_back(Logger::format(code, msg, loc, notes));
        }};
    auto buf = Util::OutputBuffer{};
    auto out = Output::make_text_output(buf);
    auto grd = Control::Grounder{log, *store, opts, gopts, *out};
    auto params = Input::ProgramParamVec{{store->string("base"), {}}};
    grd.parse("p.");
    grd.mark_unsat();
    grd.parse("q(.");
    REQUIRE(msgs.empty());
    REQUIRE(grd.ground(params) == GroundResult::unsatisfiable);
}

} // namespace CppClingo::Test
