#include "test.hh"

#include <clingo/input/program.hh>

#include <catch2/catch_test_macros.hpp>

namespace CppClingo::Input::Test {

namespace {

using SV = std::vector<std::string>;

auto rewrite_program(std::vector<char const *> const &stms) -> SV {
    ParseHelper ph;
    UnprocessedProgram upr;
    for (auto const *str : stms) {
        if (auto stm = ph.statement(str); stm) {
            upr.add(ph.store(), *stm);
        }
    }
    auto opts = RewriteOptions{};
    Program prg{opts};
    prg.join(ph.logger(), ph.store(), upr);
    SV ret;
    prg.visit_stms(ph.store(), [&ret](auto const &stm) { ret.emplace_back(to_str(stm)); });
    return ret;
}

//! Parse and rewrite the given statements returning the reported messages.
auto rewrite_messages(std::vector<char const *> const &stms) -> SV {
    ParseHelper ph;
    UnprocessedProgram upr;
    for (auto const *str : stms) {
        if (auto stm = ph.statement(str); stm) {
            upr.add(ph.store(), *stm);
        }
    }
    auto opts = RewriteOptions{};
    Program prg{opts};
    auto failed = false;
    try {
        prg.join(ph.logger(), ph.store(), upr);
    } catch (rewrite_error const &) {
        failed = true;
    }
    SV ret;
    for (auto const &[code, msg] : ph.messages()) {
        ret.emplace_back(msg);
    }
    if (failed) {
        ret.emplace_back("rewriting failed");
    }
    return ret;
}

//! Parse and rewrite the given statements returning the messages about undefined predicates.
auto check_messages(std::vector<char const *> const &stms) -> SV {
    ParseHelper ph;
    UnprocessedProgram upr;
    for (auto const *str : stms) {
        if (auto stm = ph.statement(str); stm) {
            upr.add(ph.store(), *stm);
        }
    }
    auto opts = RewriteOptions{};
    Program prg{opts};
    prg.join(ph.logger(), ph.store(), upr);
    prg.check(ph.logger());
    SV ret;
    for (auto const &[code, msg] : ph.messages()) {
        ret.emplace_back(msg);
    }
    return ret;
}

} // namespace

TEST_CASE("check_undefined") {
    REQUIRE(check_messages({"#project p(1)."}) == SV{"<string>:1:10-14: info: undefined predicate p/1"});
    REQUIRE(check_messages({"#project -p(X) : q(X).", "q(1)."}) ==
            SV{"<string>:1:10-15: info: undefined predicate -p/1"});
    REQUIRE(check_messages({"#project p/1."}) == SV{"<string>:1:1-14: info: undefined predicate p/1"});
    REQUIRE(check_messages({"#heuristic p(1). [1,true]"}) == SV{"<string>:1:12-16: info: undefined predicate p/1"});
    REQUIRE(check_messages({"#project p(1).", "p(1)."}).empty());
    REQUIRE(check_messages({"#project p(1).", "#defined p/1."}).empty());
}

TEST_CASE("rewrite_program") {
    // test const evaluation
    REQUIRE(
        rewrite_program({"#const n = 1.", "#const m = n.", "#program part(k,n).", "a(k,n).", "b(k,m,X) :- a(k,X)."}) ==
        SV{"#const n=1. [default]", "#const m=1. [default]", "#program part(k,n).", "a(k,n).", "b(k,1,X) :- a(k,X)."});
    // constants with undefined values are rejected (program parameters are not visible in const statements)
    REQUIRE_THROWS(rewrite_program({"#const n = 1.", "#const o = n+k.", "#program part(k).", "a(k,o)."}));
    // test parameter mapping
    REQUIRE(rewrite_program({"#program a(x,y).", "p(x,z).", "#program a(y,z).", "p(y,z)."}) ==
            SV{"#program a(x,y).", "p(x,z).", "p(x,y)."});
    REQUIRE(rewrite_program({"#program a(x,y).", "p(x,z).", "#program a(y,z).", "p(x,z)."}) ==
            SV{"#program a(__p_0,y).", "p(__p_0,z).", "p(x,y)."});
    REQUIRE(rewrite_program({"#program a(x,y).", "p(x,z).", "#program a(y,z).", "p(x,z,__p_0)."}) ==
            SV{"#program a(__p_1,y).", "p(__p_1,z).", "p(x,y,__p_0)."});
    // duplicate parameters are rejected
    REQUIRE(rewrite_messages({"#program a(k,k).", "p(k)."}) ==
            SV{"<string>:1:1-17: error: duplicate parameter in program directive:\n  #program a(k,k).",
               "rewriting failed"});
    // test theory rewriting
    REQUIRE(
        rewrite_program({"#theory x { t { + : 0, binary, left }; &a/0: t, any }.", "&a{ x+y+z }."}) ==
        SV{"#theory x {\n  t { + : 0, binary, left };\n  &a/0: t, any\n}.", "#program base.", "&a { ((x + y) + z) }."});
}

TEST_CASE("rewrite_negated_params") {
    // negated parameters and constants in facts
    REQUIRE(rewrite_program({"#const c = 3.", "#const d = f.", "#const e = \"s\".", "#program p(n).", "a(-n).",
                             "b(f(-n)).", "c(-c).", "d(-d).", "e(-e)."}) ==
            SV{"#const c=3. [default]", "#const d=f. [default]", "#const e=\"s\". [default]", "#program p(n).",
               "c(-3).", "d(-f).", "a(-n).", "b(f(-n)).", "e(-\"s\")."});
    // negated identifiers in atom positions are not replaced
    REQUIRE(rewrite_program({"#const c = 3.", "#program p(n).", "-c :- s.", "-n :- s.", ":- -c, -n."}) ==
            SV{"#const c=3. [default]", "#program p(n).", "-c :- s.", "-n :- s.", " :- -c; -n."});
    // theory atom names are not identifiers but their arguments may contain some
    REQUIRE(rewrite_program({"#theory x { t { }; &n/0: t, any; &a/1: t, any }.", "#program p(n).", "&n { } :- s(n).",
                             "&a(n) { } :- s(n)."}) == SV{"#theory x {\n  t { };\n  &n/0: t, any;\n  &a/1: t, any\n}.",
                                                          "#program p(n).", "&n :- s(n).", "&a(n) :- s(n)."});
    // identifiers in theory terms are not used as parameter names
    REQUIRE(rewrite_program({"#theory x { t { }; &b/0: t, any }.", "#program a(x,y).", "&b { x } :- s(y).",
                             "#program a(y,z).", "&b { x } :- s(z)."}) ==
            SV{"#theory x {\n  t { };\n  &b/0: t, any\n}.", "#program a(__p_0,y).", "&b { __p_0 } :- s(y).",
               "&b { x } :- s(y)."});
    // parameters in theory terms
    REQUIRE(rewrite_program({"#theory x { t { }; &a/0: t, any }.", "#program p(n).", "&a { n; f(n) } :- s(n)."}) ==
            SV{"#theory x {\n  t { };\n  &a/0: t, any\n}.", "#program p(n).", "&a { n; f(n) } :- s(n)."});
}

TEST_CASE("rewrite_theory_pools") {
    // pools in names can refer to different definitions
    auto const *thy = "#theory x { s { + : 0, binary, left }; t { + : 0, binary, right }; "
                      "&a/0: s, any; &a/1: s, any; &a/2: t, any; &d/1: s, directive }.";
    auto rewrite = [thy](char const *stm) {
        auto res = rewrite_program({thy, stm});
        REQUIRE(res.size() >= 2);
        res.erase(res.begin(), res.begin() + 2);
        return res;
    };
    REQUIRE(rewrite("b :- &a(1;2) { }.") == SV{"b :- &a(1).", "b :- &a(2)."});
    REQUIRE(rewrite("b :- not &a(1;) { }.") == SV{"b :- not &a(1).", "b :- not &a."});
    REQUIRE(rewrite("&a(1;2) { }.") == SV{"&a(1).", "&a(2)."});
    REQUIRE(rewrite("&a(1;1,2) { x+y+z }.") == SV{"&a(1) { ((x + y) + z) }.", "&a(1,2) { (x + (y + z)) }."});
    REQUIRE(rewrite("&a(X;X,Y) { x : q(_) } :- p(X,Y).").size() == 2);
    REQUIRE(rewrite("&d(1;2) { }.") == SV{"&d(1).", "&d(2)."});
    // errors are reported once
    auto msgs = rewrite_messages({thy, "&a(1;2) { 1 ++ 2 }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `++`"));
    msgs = rewrite_messages({thy, "&a(1;1,2,3) { }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("atom definition not found `a/3`"));
    msgs = rewrite_messages({thy, "&d(1;2) { } :- 1<2."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("theory directive may only occur as fact"));
    // variables have to be global in all alternatives
    msgs = rewrite_messages({thy, "b :- &a(X;1) { x : q(X) }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].find("unsafe variables in") != std::string::npos);
}

TEST_CASE("rewrite_theory_errors") {
    // operators of the second theory are found
    REQUIRE(
        rewrite_messages({"#theory x { s { + : 0, binary, left }; &a/0: s, any }.",
                          "#theory y { t { * : 0, binary, left }; &b/0: t, any }.", "&a { 1 + 2 }.", "&b { 1 * 2 }."})
            .empty());
    // unknown operators are reported once
    auto msgs = rewrite_messages({"#theory x { t { + : 0, binary, left }; &a/0: t, any }.", "&a { 1 ++ (2 ++ 3) }."});
    REQUIRE(msgs.size() == 3);
    REQUIRE(msgs[0].ends_with("cannot parse operator `++`"));
    REQUIRE(msgs[1].ends_with("cannot parse operator `++`"));
    REQUIRE(msgs[2] == "rewriting failed");
    // missing spaces between operators are hinted at
    auto const *ops = "#theory x { t { - : 0, unary; * : 1, binary, left; ** : 2, binary, right }; &a/0: t, any }.";
    msgs = rewrite_messages({ops, "&a { -x;-y }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `;-` (missing space in `; -`?)"));
    msgs = rewrite_messages({ops, "&a { x**-y }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `**-` (missing space in `** -`?)"));
    msgs = rewrite_messages({ops, "&a { --x }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `--` (missing space in `- -`?)"));
    msgs = rewrite_messages({ops, "&a { x***y }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `***`"));
    // guards name the operator and hint at missing spaces
    auto const *grd = "#theory x { t { - : 0, unary }; &a/0: t, {=,<=}, t, any; &b/0: t, any }.";
    msgs = rewrite_messages({grd, "&a { x }<=-y."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with(
        "unexpected guard `<=-` in theory atom, expected one of `<=` `=` (missing space in `<= -`?)"));
    msgs = rewrite_messages({grd, "&a { x } < y."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("unexpected guard `<` in theory atom, expected one of `<=` `=`"));
    msgs = rewrite_messages({grd, "&b { x } = y."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("unexpected guard `=` in theory atom, `&b/0` has no guard"));
    // unparsed terms end with their last element
    msgs = rewrite_messages({"#theory x { t { + : 0, binary, left }; &a/0: t, any }.", "&a { 1 ++ (2,3); 4 }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].starts_with("<string>:1:6-16: error: cannot parse operator `++`"));
    // theory atoms are parsed once on the written statement
    auto const *thy = "#theory x { t { + : 0, binary, left }; &a/0: t, any; &b/0: t, body; &d/1: t, directive }.";
    msgs = rewrite_messages({thy, "&a { 1 ++ 2 } :- p(1;2)."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `++`"));
    msgs = rewrite_messages({thy, "&a { 1 ++ 2 : 1>2 }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("cannot parse operator `++`"));
    msgs = rewrite_messages({thy, "&b { 1 } :- 1>2."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("theory atom may only occur in body"));
    // directives are checked against the written body
    msgs = rewrite_messages({thy, "&d(1) { 1 } :- 1<2."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("theory directive may only occur as fact"));
    msgs = rewrite_messages({thy, "p :- &d(1) { 1 }."});
    REQUIRE(msgs.size() == 2);
    REQUIRE(msgs[0].ends_with("theory directive may only occur as fact"));
    REQUIRE(rewrite_program({thy, "&d(1..2) { 1 }."}) ==
            SV{"#theory x {\n  t { + : 0, binary, left };\n  &a/0: t, any;\n  &b/0: t, body;\n  &d/1: t, directive\n}.",
               "#program base.", "&d(__A_0) { 1 } :- __A_0=1..2."});
}

TEST_CASE("rewrite_errors") {
    // errors of all statements are reported
    auto msgs = rewrite_messages(
        {"a :- X>1.", "b :- Y>1.", "#theory x { t { }; &a/0: t, any }.", "&a { 1 + 2 }.", "c :- &a { 1 }."});
    REQUIRE(msgs.size() == 4);
    REQUIRE(msgs[0].starts_with("<string>:1:1-10: error: unsafe variables"));
    REQUIRE(msgs[1].starts_with("<string>:1:1-10: error: unsafe variables"));
    REQUIRE(msgs[2].ends_with("cannot parse operator `+`"));
    REQUIRE(msgs[3] == "rewriting failed");
}

TEST_CASE("rewrite_message_limit") {
    // errors are reported even if info messages exhausted the limit
    auto stms = std::vector<char const *>(default_message_limit, "p :- a+1 > 0.");
    stms.emplace_back("q :- X > 0.");
    auto msgs = rewrite_messages(stms);
    REQUIRE(msgs.size() == default_message_limit + 2);
    REQUIRE(msgs[default_message_limit].find("error: unsafe variables") != std::string::npos);
    REQUIRE(msgs.back() == "rewriting failed");
}

TEST_CASE("rewrite_bounds") {
    // products with constants on the side that is subtracted
    REQUIRE(rewrite_program({"h :- X=0..3; Y=0..3; (X+Y+1)*2<=6."}) ==
            SV{"#program base.", "h :- X=0..2; Y=0..2; (X+Y+1)*2<=6."});
    REQUIRE(rewrite_program({"h :- X=0..3; Y=0..3; 6>=(X+Y+1)*2."}) ==
            SV{"#program base.", "h :- X=0..2; Y=0..2; 6>=(X+Y+1)*2."});
    // variables whose value is fixed by bounds are substituted
    REQUIRE(rewrite_program({"h(X) :- X=1..3; X>2."}) == SV{"#program base.", "h(3)."});
    REQUIRE(rewrite_program({"h(X,Y) :- X=1..3; X>2; Y=X+1."}) == SV{"#program base.", "h(3,4)."});
    REQUIRE(rewrite_program({"h(X) :- p(X); X>=3; X<=3."}) == SV{"#program base.", "h(3) :- p(3)."});
    REQUIRE(rewrite_program({"h :- 2=1..X; X=3."}) == SV{"#program base.", "h."});
    REQUIRE(rewrite_program({"h :- 7=1..X; X=3."}) == SV{"#program base."});
    // interval literals with linear left-hand sides bound their variable
    REQUIRE(rewrite_program({"h(X) :- X+1=1..3."}) == SV{"#program base.", "h(X) :- 1*X+1=1..3."});
    REQUIRE(rewrite_program({"h(X) :- 2*X=1..7; X<3."}) == SV{"#program base.", "h(X) :- 2*X+0=1..7; X=1..2."});
    REQUIRE(rewrite_program({"h(X) :- X+1=1..3; X>1."}) == SV{"#program base.", "h(2)."});
    REQUIRE(rewrite_program({"h(X) :- X+1=1..3; X>5."}) == SV{"#program base."});
    // bounds implied by interval literals are dropped independent of their order
    REQUIRE(rewrite_program({"h(X) :- X>=0; X+1=1..3."}) == SV{"#program base.", "h(X) :- 1*X+1=1..3."});
    REQUIRE(rewrite_program({"h(X) :- X+1=1..3; X>=0."}) == SV{"#program base.", "h(X) :- 1*X+1=1..3."});
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); X>=1; X=1..Y."}) ==
            SV{"#program base.", "h(X,Y) :- p(X,Y); X=1..Y; Y>=1."});
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); X=1..Y; X>=1."}) ==
            SV{"#program base.", "h(X,Y) :- p(X,Y); X=1..Y; Y>=1."});
    // comparisons with intervals do not need auxiliary variables
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); X<1..Y."}) == SV{"#program base.", "h(X,Y) :- p(X,Y); X<Y; Y=1..Y."});
    REQUIRE(rewrite_program({"X<1..Y :- p(X,Y)."}) == SV{"#program base.", " :- p(X,Y); 1=1..Y; X>=1."});
    REQUIRE(rewrite_program({"h(X) :- p(X); X!=1..3."}) == SV{"#program base.", "h(X) :- p(X)."});
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); X!=1..Y."}) ==
            SV{"#program base.", "h(X,Y) :- p(X,Y); 1!=X; Y=1..Y.", "h(X,Y) :- p(X,Y); X!=Y; Y=1..Y."});
    REQUIRE(rewrite_program({"X=1..Y :- p(X,Y)."}) ==
            SV{"#program base.", " :- p(X,Y); Y=1..Y; 1!=X.", " :- p(X,Y); Y=1..Y; X!=Y."});
    REQUIRE(rewrite_program({"X!=1..Y :- p(X,Y)."}) == SV{"#program base.", " :- p(X,Y); X=1..Y; Y>=1."});
    // conditions just checking that an interval is non-empty are not true
    REQUIRE(rewrite_program({"h(S) :- d(X); S = #sum { 1; 2 : X..1!=3 }."}) ==
            SV{"#program base.", "h(S) :- d(X); S = #sum { 1; 2: 1=X..1 }."});
    REQUIRE(rewrite_program({"h(X) :- d(X); #false : X..1!=3."}) ==
            SV{"#program base.", "h(X) :- d(X); #false: 1=X..1."});
    // comparisons are kept if inequalities over their variables have been dropped
    REQUIRE(rewrite_program({"q(G) :- G=0..3; #false : 3<G, -G<=H, H=0..G."}) ==
            SV{"#program base.", "q(G) :- G=0..3; #false: 3<G, H=0..G, -G<=H."});
    REQUIRE(rewrite_program({"q(G,S) :- G=0..3; S=#count { H : G>1, H>=-G, H=0..G }."}) ==
            SV{"#program base.", "q(G,S) :- G=0..3; S = #count { H: G>1, H=0..G, H>=-G }."});
    // the comparisons replacing intervals are simplified like written ones
    REQUIRE(rewrite_program({"h(X) :- p(X); (1..X)<a."}) == SV{"#program base.", "h(X) :- p(X); 1=1..X."});
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); |X|!=1..Y."}) == SV{"#program base.",
                                                                    "h(X,Y) :- p(X,Y); Y=1..Y; __A_0=|X|; 1!=__A_0.",
                                                                    "h(X,Y) :- p(X,Y); Y=1..Y; __A_0=|X|; __A_0!=Y."});
    REQUIRE(rewrite_program({"h(X,W) :- p(X,W); ((W*-1)..X)<=3."}) ==
            SV{"#program base.", "h(X,W) :- p(X,W); 3>=-1*W+0; -1*W+0=-1*W..X; W>=-3."});
    // negated linear terms are linear terms
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); q(-(X+Y))."}) ==
            SV{"#program base.", "h(X,Y) :- p(X,Y); q(-1*__A_0+0); __A_0=X+Y."});
    // intervals at the end of written chains stay interval literals
    REQUIRE(rewrite_program({"h(X,Y) :- p(X,Y); X<Y=1..3."}) ==
            SV{"#program base.", "h(X,Y) :- p(X,Y); Y=1..3; X<Y; X<=2."});
    // bounds are computed again after substituting a variable fixed by bounds
    REQUIRE(rewrite_program({"h(Z) :- X>=1; X<=1; Z<X*X; Z>=0."}) == SV{"#program base.", "h(0)."});
    REQUIRE(rewrite_program({"h(Z) :- X>=1; X<=1; Z<X*X+1; 0<=Z."}) == SV{"#program base.", "h(Z) :- Z=0..1."});
    // bounds are computed again after evaluating an aggregate whose elements bounds made false
    REQUIRE(rewrite_program({"h(X) :- X=2..3; q(X); X <= #count { Y : d(Y), X<=1 }."}) == SV{"#program base."});
    REQUIRE(rewrite_program({":~ X=2..3; #sum+ { X,Y : d(Y), X<2 } < X. [1@1,X]"}) ==
            SV{"#program base.", " :~ X=2..3. [1@1,X]"});
    REQUIRE(rewrite_program({"h(X) :- d(X); #sum { 2,a : d(Y), X+1<=X } <= X+1."}) ==
            SV{"#program base.", "h(X) :- d(X); 0<=1*X+1; X>=-1."});
    // substitutions that introduce new auxiliary variables do not loop
    REQUIRE(rewrite_messages({" :- (Y-Y)=Y<=((Y&X)..|Y|)."}).back() == "rewriting failed");
}

TEST_CASE("rewrite_removed_parts") {
    auto unsafe = [](std::vector<char const *> const &stms) {
        auto msgs = rewrite_messages(stms);
        return !msgs.empty() && msgs.back() == "rewriting failed";
    };
    // statements whose body is false
    REQUIRE(unsafe({"h(X) :- #false."}));
    REQUIRE(unsafe({"h(X) :- 1 > 2; p(Y)."}));
    REQUIRE(unsafe({"h(X) :- Y = 1; Y = 2."}));
    REQUIRE(unsafe({"h(X) :- Y < 1; Y > 2."}));
    REQUIRE(unsafe({":~ p(X); 1 > 2. [Y]"}));
    REQUIRE(unsafe({"#show X : 1 > 2."}));
    // bounds and assignments still bind variables
    REQUIRE(!unsafe({"h(X) :- X > 0; X < 3; 1 > 2."}));
    REQUIRE(!unsafe({"h(X) :- X > 0; X < 3; Y = 1; Y = 2."}));
    REQUIRE(!unsafe({"h(X,Y) :- X+Y > 5; X = 1..2; Y = 1..2."}));
    // kept parts with auxiliary variables are safe
    REQUIRE(!unsafe({"p(X+Y) : #false :- q(X,Y)."}));
    REQUIRE(!unsafe({"p(@f(X)) : 1 > 2 | h :- q(X)."}));
    REQUIRE(unsafe({"p(X+Z) : #false :- q(X,Y)."}));
    // operations whose evaluation fails are kept with their simplified arguments
    REQUIRE(!unsafe({" :- p(f(Y,@g(a*Y)))."}));
    REQUIRE(!unsafe({" :- not (X..Y)>=@g(X); not (1..a)>=(((Y..1)/X)..X)."}));
    REQUIRE(unsafe({" :- not a!=f((Y..a),X)."}));
    // in kept parts, terms that are never numbers are not substituted into arithmetic operations
    REQUIRE(!unsafe({"h :- r(W); Z=f(W); p(Z+1)."}));
    REQUIRE(!unsafe({"h :- r(W); Z=(W,0); #count { X : p(Z+1), q(X) } < 1."}));
    REQUIRE(unsafe({" :- (W..a)!=Y=0."}));
    REQUIRE(!unsafe({" :- p(f(X,(X?a)))."}));
    // kept parts can contain negated comparisons, which are neither assignments nor bounds
    REQUIRE(!unsafe({" :- p(W) : d(W), not not ((1,2)..-W)!=W."}));
    REQUIRE(!unsafe({" :- not not (1,2)..X != X; p(X)."}));
    REQUIRE(!unsafe({"h(X) :- not not X=1..3; 1 > 2."}));
    // only equalities with intervals bind variables and imply bounds
    REQUIRE(!unsafe({"h :- 1..2 != X; X=1..3."}));
    REQUIRE(!unsafe({"h :- X=1..3; 1..2 != X."}));
    REQUIRE(unsafe({"h :- X != 1..2."}));
    // the result does not depend on the values of constants
    for (auto const *n : {"#const n = 1.", "#const n = 3."}) {
        REQUIRE(!unsafe({n, "h(X) :- X > 0; X < 3; Y < n; Y > 1."}));
        REQUIRE(unsafe({n, "h :- p(X) : n > 2."}));
        REQUIRE(unsafe({n, "h :- p(X) : Y < n, Y > 1."}));
        REQUIRE(unsafe({n, "h :- n > 2 : not p(X)."}));
        REQUIRE(unsafe({n, "h :- #count { X : n > 2 } = 0."}));
        REQUIRE(unsafe({n, "h :- #count { 1 : n > 2, not p(X) } = 0."}));
        REQUIRE(unsafe({n, "{ n > 2 : not p(X) }."}));
        REQUIRE(unsafe({n, "h | n > 2 : not p(X)."}));
    }
    // messages about undefined operations are reported once
    REQUIRE(rewrite_messages({"h(X) :- q(X); p(1/0)."}).size() == 1);
    // undefined operations are reported where they occur but not again by enclosing operations
    REQUIRE(rewrite_messages({"p(1+|a|)."}).size() == 1);
    REQUIRE(rewrite_messages({"p(1+(1+a))."}).size() == 1);
    REQUIRE(rewrite_messages({"p(1..(2+a))."}).size() == 1);
    REQUIRE(rewrite_messages({"p(1+a)."}).size() == 1);
    // empty intervals are silent, also in enclosing operations
    REQUIRE(rewrite_messages({"p(1+(3..2))."}).empty());
    REQUIRE(rewrite_messages({"p(X) :- X = 1..(3..2)."}).empty());
    // removed statements stay removed
    REQUIRE(rewrite_program({"h(X) :- X > 0; X < 3; 1 > 2."}) == SV{"#program base."});
}

TEST_CASE("check_const") {
    for (auto const *stm : {"#const n = X+1.", "#const n = |X|.", "#const n = -X."}) {
        REQUIRE(rewrite_messages({stm}).size() == 1);
    }
    REQUIRE(rewrite_messages({"#const n = (1;2)+1."}) ==
            SV{"<string>:1:12-17: error: pools not permitted in this context"});
    REQUIRE(rewrite_messages({"#const n = @f(1)+1."}) ==
            SV{"<string>:1:12-17: error: external functions not permitted in this context"});
    REQUIRE(rewrite_messages({"#const n = -(1..2)."}) ==
            SV{"<string>:1:14-18: error: intervals not permitted in this context"});
}

TEST_CASE("check_projection") {
    // projections in symbolic functions, their classical negations, and tuples
    for (auto const *stm : {"h :- p(*).", "h :- -p(*).", "h :- not -p(*).", "h :- p(-f(*)).", "h :- q: p(*)."}) {
        REQUIRE(rewrite_messages({stm}).empty());
    }
    // projections in heads, arithmetic terms, and external functions
    for (auto const *stm : {"p(*).", "h :- p(~f(*)).", "h :- p(@f(*)).", "#show p(*): q."}) {
        auto msgs = rewrite_messages({stm});
        REQUIRE(msgs.size() == 1);
        REQUIRE(msgs.front().ends_with("error: projection not permitted in this context"));
    }
}

TEST_CASE("rewrite_substitute") {
    REQUIRE(rewrite_program({"p(Y) :- X=10, Y = #sum { X: X=11; Z: Z=2; Z: Z=3 }."}) == SV{"#program base.", "p(5)."});
    REQUIRE(rewrite_program({
                "#theory t { t {}; &p/0 : t, {<=}, t, any }.",
                "&p { P: P=1, p(Q), Q=2 } <= R :- R=1, p(S), S=2.",
            }) == SV{
                      "#theory t {\n  t { };\n  &p/0: t, {<=}, t, any\n}.",
                      "#program base.",
                      "&p { P: P=1, p(2) } <= R :- R=1; p(2).",
                  });
    // global variables in theory element tuples are not substituted either
    auto const *thy = "#theory t { t {}; &p/0 : t, any }.";
    auto const *thy_out = "#theory t {\n  t { };\n  &p/0: t, any\n}.";
    REQUIRE(rewrite_program({thy, "&p { S } :- p(S); S=2."}) ==
            SV{thy_out, "#program base.", "&p { S } :- p(S); S=2."});
    REQUIRE(rewrite_program({thy, "h :- &p { S }; p(S); S=2."}) ==
            SV{thy_out, "#program base.", "h :- p(S); S=2; &p { S }."});
    REQUIRE(rewrite_program({thy, "&p { S } :- p(S); T=S+1; T=2."}) ==
            SV{thy_out, "#program base.", "&p { S } :- p(S); 1*S+1=2; S=1."});
    // assignments of terms whose evaluation can fail are kept as checks if
    // the variable occurs nowhere else outside of elements
    REQUIRE(rewrite_program({"q :- p(K); Z=K+1."}) == SV{"#program base.", "q :- p(K); Z=1*K+1."});
    REQUIRE(rewrite_program({"q :- p(K); Z=-K."}) == SV{"#program base.", "q :- p(K); Z=-K."});
    REQUIRE(rewrite_program({"q(Z) :- p(K); Z=K+1."}) == SV{"#program base.", "q(1*K+1) :- p(K)."});
    REQUIRE(rewrite_program({"q :- p(K); Z=K+1; not r(Z)."}) == SV{"#program base.", "q :- p(K); not r(1*K+1)."});
    REQUIRE(rewrite_program({"q :- p(K); Z=K+1; #count { 1: r(Z) } = 0."}) ==
            SV{"#program base.", "q :- p(K); Z=1*K+1; 0 = #count { 1: r(Z) }."});
    REQUIRE(rewrite_program({"q :- p(K); Z=K+1; r(Z): s."}) == SV{"#program base.", "q :- p(K); Z=1*K+1; r(Z): s."});
    REQUIRE(rewrite_program({"q(K) :- p(K); #count { 1: Z=K+1 } = 0."}) ==
            SV{"#program base.", "q(K) :- p(K); 0 = #count { 1: Z=1*K+1 }."});
    REQUIRE(rewrite_program({"q(K) :- p(K); #count { Z: Z=K+1 } = 0."}) ==
            SV{"#program base.", "q(K) :- p(K); 0 = #count { 1*K+1 }."});
    REQUIRE(rewrite_program({"q(Z) :- p(K); Z=f(K)."}) == SV{"#program base.", "q(f(K)) :- p(K)."});
    REQUIRE(rewrite_program({"q(Y) :- X=1; Y=X+1."}) == SV{"#program base.", "q(2)."});
    // the assigned variable can occur on either side
    REQUIRE(rewrite_program({"q(Z) :- p(K); f(K)=Z."}) == SV{"#program base.", "q(f(K)) :- p(K)."});
    REQUIRE(rewrite_program({"q(K) :- p(K); #count { Z: d(Z), K=Z } = 0."}) ==
            SV{"#program base.", "q(K) :- p(K); 0 = #count { K: d(K) }."});
    // parameters are bound from outside and are never assigned
    REQUIRE(rewrite_program({"#program b(k).", "p(X) :- q(X); k=X."}) == SV{"#program b(k).", "p(k) :- q(k)."});
    REQUIRE(rewrite_program({"#program b(k).", "h :- q(X); #min { Y: d(Y), X=k } = 2."}) ==
            SV{"#program b(k).", "h :- q(X); 2 = #min { Y: d(Y), X=k }."});
    // substitution can expose relations that have to be unpooled again
    REQUIRE(rewrite_program({"Z < { X<=0 } :- p(Z); X=0."}) == SV{"#program base.", " :- p(Z); Z>=1."});
    REQUIRE(rewrite_program({"Z < { X<=0 } < 2 :- p(Z); X=0."}) == SV{"#program base.", " :- p(Z); Z>=1."});
    REQUIRE(rewrite_program({"q(Z) :- p(Z); X=0; not Z < #count { 1: X<=0 }."}) ==
            SV{"#program base.", "q(Z) :- p(Z); Z>=1."});
    REQUIRE(rewrite_program({"q(Z) :- p(Z); X=0; Z < #count { 1: X<=0 } < 2."}) ==
            SV{"#program base.", "q(Z) :- p(Z); Z<1."});
    // assignments are kept if variables would leave their scope
    REQUIRE(rewrite_messages({"h :- X=Y."}).back() == "rewriting failed");
    REQUIRE(rewrite_messages({"h :- X=f(Y)."}).back() == "rewriting failed");
    REQUIRE(rewrite_messages({"h :- #count { 1 : X=Y } > 0."}).back() == "rewriting failed");
    REQUIRE(rewrite_messages({"h(Y) :- #count { X : p(X), W < 1 } >= Y; W=X; q(Y)."}).back() == "rewriting failed");
    REQUIRE(rewrite_program({"h :- p(X); Y=X."}) == SV{"#program base.", "h :- p(X)."});
    REQUIRE(rewrite_program({"h :- #count { 1 : X=Y, p(Y) } > 0."}) ==
            SV{"#program base.", "h :- #count { 1: p(*) } > 0."});
    REQUIRE(rewrite_program({"h(Y) :- q(Y); #count { X : p(X), W < 1 } >= Y; W=X; r(X)."}) ==
            SV{"#program base.", "h(Y) :- q(Y); r(X); #count { X: p(X), X<1 } >= Y."});
    // substitution does not introduce additional auxiliary variables
    REQUIRE(rewrite_program({" :- X=1; Y < @g(Z*W); p(X,Y,Z,W)."}) ==
            SV{"#program base.", " :- p(1,Y,Z,W); __A_0=@g(Z*W); Y<__A_0."});
    REQUIRE(rewrite_program({"h(X) :- p(@g(X+1)); q(X)."}) ==
            SV{"#program base.", "h(X) :- p(__A_0); q(X); __A_0=@g(1*X+1)."});
    // substituted terms of form --K are linear in arithmetic operations
    REQUIRE(rewrite_program({"x :- c(K); q(W+W): d(W), -(-K)=W."}) ==
            SV{"#program base.", "x :- c(K); q(2*K+0): d(-(-K))."});
    REQUIRE(rewrite_program({"p(X) :- d(2*(-(-X)))."}) == SV{"#program base.", "p(X) :- d(2*X+0)."});
}

} // namespace CppClingo::Input::Test
