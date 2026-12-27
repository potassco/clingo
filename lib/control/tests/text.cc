#include <clingo/control/grounder.hh>

#include <clingo/output/text.hh>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <ranges>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace CppClingo::Test {

TEST_CASE("grounder_text") {
    auto store = make_symbol_store(true, false);
    SECTION("ground") {
        auto opts = Input::RewriteOptions{};
        auto gopts = Control::GroundOptions{};
        auto log = Logger{};
        log.set_level(LogLevel::error);
        auto buf = Util::OutputBuffer{};
        auto out = Output::make_text_output(buf);
        auto grd = Control::Grounder{log, *store, opts, gopts, *out};
        auto params = Input::ProgramParamVec{{store->string("base"), {}}};
        SECTION("fact") {
            grd.parse("#show. a.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a.\n#show.\n");
        }
        SECTION("tuple_lookup") {
            // looking up atoms with tuple arguments finds tuples without constructing them
            grd.parse("#show. q(1,2). q(1,3). {p((1,3))}. r(X,Y) :- q(X,Y), p((X,Y)). s(X,Y) :- q(X,Y), not p((X,Y)).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "q(1,2).\n"
                                  "q(1,3).\n"
                                  "{ p((1,3)) }.\n"
                                  "r(1,3) :- p((1,3)).\n"
                                  "s(1,2).\n"
                                  "s(1,3) :- not p((1,3)).\n"
                                  "#show.\n");
        }
        SECTION("basic") {
            grd.parse("#show. a. b :- a.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a.\n"
                                  "b.\n#show.\n");
        }
        SECTION("sort_domain") {
            grd.parse("#show. d(1..3). chain(X,Y) :- (X,Y) = #sort { Z : d(Z) }.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "chain(1,2).\n"
                                  "chain(2,3).\n"
                                  "#show.\n");
        }
        SECTION("sort_domain_keyed") {
            grd.parse("#show. key(a;b). d(a,3). d(a,1). d(a,2). d(b,5). d(b,4). "
                      "chain(K,X,Y) :- key(K), (X,Y) = #sort { Z : d(K,Z) }.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(a,3).\n"
                                  "d(a,1).\n"
                                  "d(a,2).\n"
                                  "d(b,5).\n"
                                  "d(b,4).\n"
                                  "key(a).\n"
                                  "key(b).\n"
                                  "chain(a,1,2).\n"
                                  "chain(a,2,3).\n"
                                  "chain(b,4,5).\n"
                                  "#show.\n");
        }
        SECTION("sort_recursive") {
            grd.parse("#show. d(1). d(2) :- d(1). d(3) :- chain(1,2). "
                      "chain(X,Y) :- (X,Y) = #sort { Z : d(Z) }.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3) :- chain(1,2).\n"
                                  "chain(1,2) :- (1,2) = #sort { 1; 2 }.\n"
                                  "chain(2,3) :- (2,3) = #sort { 2; 3: d(3) }.\n"
                                  "#show.\n");
        }
        SECTION("sort_recursive_keyed") {
            grd.parse("#show. key(a;b). { d(1..2) }. "
                      "chain(K,X,Y) :- key(K), (X,Y) = #sort { (K,Z) : d(Z) }.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "key(a).\n"
                                  "key(b).\n"
                                  "{ d(1) }.\n"
                                  "{ d(2) }.\n"
                                  "chain(a,(a,1),(a,2)) :- ((a,1),(a,2)) = #sort { (a,1): d(1); (a,2): d(2) }.\n"
                                  "chain(b,(b,1),(b,2)) :- ((b,1),(b,2)) = #sort { (b,1): d(1); (b,2): d(2) }.\n"
                                  "#show.\n");
        }
        SECTION("sort_multiple_non_domain") {
            grd.parse("#show. { d(1..2) }. { e(3..4) }. "
                      "pair(A,B,C,D) :- (A,B) = #sort { X : d(X) }, (C,D) = #sort { Y : e(Y) }.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() ==
                    "{ d(1) }.\n"
                    "{ d(2) }.\n"
                    "{ e(3) }.\n"
                    "{ e(4) }.\n"
                    "pair(1,2,3,4) :- (1,2) = #sort { 1: d(1); 2: d(2) }; (3,4) = #sort { 3: e(3); 4: e(4) }.\n"
                    "#show.\n");
        }
        SECTION("bug-min") {
            grd.parse(R"(
                edge(1,2).
                edge(2,3).

                dom(1,2).
                dom(2,3).
                dom(1,3).

                dist(X,X,0) :- X=1..3.
                dist(X,Y,M+1) :- dom(X,Y), M = #min{N: dist(X,Z,N), edge(Z,Y)}, M != #sup.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "edge(1,2).\n"
                                  "edge(2,3).\n"
                                  "dom(1,2).\n"
                                  "dom(2,3).\n"
                                  "dom(1,3).\n"
                                  "dist(1,1,0).\n"
                                  "dist(2,2,0).\n"
                                  "dist(3,3,0).\n"
                                  "dist(1,2,1) :- #min { 0 } = 0.\n"
                                  "dist(2,3,1) :- #min { 0 } = 0.\n"
                                  "dist(1,3,2) :- #min { 1: dist(1,2,1) } = 1.\n"
                                  "#show edge/2.\n"
                                  "#show dom/2.\n"
                                  "#show dist/3.\n"
                                  "#show.\n");
        }
        SECTION("shared_full_index") {
            // both occurrences of q/2 share an index; new atoms extend the
            // interval of the first one
            // NOTE: s must not be decided before grounding
            grd.parse("#show. q(1,1). q(1,2) :- s. q(2,2) :- s. s :- q(1,Y), Y<2."
                      "r(X,Y,A,B) :- q(X,Y), q(A,B). q(A,B) :- r(A,B,_,_), s.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "q(1,1).\n"
                                  "r(1,1,1,1).\n"
                                  "s.\n"
                                  "q(1,2).\n"
                                  "q(2,2).\n"
                                  "r(1,2,1,1).\n"
                                  "r(1,2,1,2).\n"
                                  "r(1,2,2,2).\n"
                                  "r(2,2,1,1).\n"
                                  "r(2,2,1,2).\n"
                                  "r(2,2,2,2).\n"
                                  "r(1,1,1,2).\n"
                                  "r(1,1,2,2).\n"
                                  "#show.\n");
        }
        SECTION("normal") {
            grd.parse("#show. a :- not b. b :- not a.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "b :- not a.\n"
                                  "a :- not b.\n"
                                  "#show.\n");
        }
        SECTION("condlit_strat") {
            grd.parse("#show. a :- not b. b :- not a. c :- a : b.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "b :- not a.\n"
                                  "a :- not b.\n"
                                  "c :- #false: b, not a.\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec") {
            grd.parse("#show. b :- b : a. a :- a : b.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "b :- b: a.\n"
                                  "a :- a: b.\n"
                                  "#show.\n");
            auto res = store->gc(false).value();
            REQUIRE(std::get<0>(res) == 1);
            // NOTE: the file name in locations is a static string and does not count
            REQUIRE(std::get<1>(res) == 3);
            REQUIRE(std::get<2>(res) == 0);
        }
        SECTION("condlit_rec") {
            grd.parse("#show. p(1..3). q(3..5). r(X) :- p(X); q(X).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            auto res = store->gc(false).value();
            REQUIRE(std::get<0>(res) == 1);
            REQUIRE(std::get<1>(res) == 14);
#ifndef CLINGO_GC_STRESS
            // NOTE: looking up q(1) and q(2) does not construct symbols; in
            // stress mode, the remaining garbage is collected while grounding
            REQUIRE(std::get<2>(res) == 1);
#endif
        }
        SECTION("condlit_rec_undefined") {
            // elements with undefined conclusions are dropped like in the stratified case
            grd.parse("#show. d(1..2). q(W) :- d(W); p(W*a) : d(W). p(X) :- q(X).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "q(1).\n"
                                  "q(2).\n"
                                  "p(1).\n"
                                  "p(2).\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec_unmatchable") {
            // the conclusion is matched against the domain of p/1, so |K| has
            // to be replaced by a variable assigned in the condition
            grd.parse("#show. c(2). { p(1..3) }. p(1) :- c(K); p(|K|) : c(W).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c(2).\n"
                                  "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "{ p(3) }.\n"
                                  "p(1) :- p(2): .\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec_fact") {
            // doubly negated literals over facts are true, which makes the conditional literal false
            grd.parse("#show. d(1..3). p(1). p(X+1) :- p(X); X < 3; not p(Y) : d(Y).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(1).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec_false") {
            // c(2) makes the conditional literal false while the recursive
            // premise still produces elements, which are no longer gathered
            grd.parse(R"(
                #show.
                d(1..4). { e }.
                c(1) :- e. c(2). c(X+1) :- c(X), d(X+1).
                c(4) :- ok.
                ok :- #false : c(X), X < 10.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c(2).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "d(4).\n"
                                  "{ e }.\n"
                                  "c(1) :- e.\n"
                                  "c(3).\n"
                                  "c(4).\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec_false_late") {
            // the conditional literal is propagated before c(3) adds a false
            // element; grounding is monotonic, so the literal is kept and its
            // output becomes false
            grd.parse(R"(
                #show.
                c(1). c(X+1) :- c(X), X < 3.
                c(9) :- ok.
                ok :- #false : c(X), X = 3.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c(1).\n"
                                  "c(2).\n"
                                  "c(3).\n"
                                  "c(9) :- ok.\n"
                                  "ok :- #false: .\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec_false_late_drop") {
            // the conditional literal is propagated with the element for
            // c(2); the false element for c(3) arrives later and replaces it,
            // and the element for c(4) is no longer added
            grd.parse(R"(
                #show.
                { f(2) }. f(3). { f(4) }.
                c(1). c(X+1) :- c(X), X < 4.
                c(9) :- ok.
                ok :- #false : c(X), X >= 2, f(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "f(3).\n"
                                  "c(1).\n"
                                  "{ f(2) }.\n"
                                  "{ f(4) }.\n"
                                  "c(2).\n"
                                  "c(3).\n"
                                  "c(9) :- ok.\n"
                                  "c(4).\n"
                                  "ok :- #false: .\n"
                                  "#show.\n");
        }
        SECTION("condlit_rec_conclusion_false_late") {
            // the conditional literal is propagated with the element for
            // c(2); the element for c(3) has a fact premise but its
            // conclusion is never derived, so it alone is output
            grd.parse(R"(
                #show.
                { f(2) }. f(3).
                c(1). c(X+1) :- c(X), X < 4.
                c(9) :- ok.
                g(X) :- f(X), c(X), X < 3.
                ok :- g(X) : c(X), X >= 2.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "f(3).\n"
                                  "c(1).\n"
                                  "{ f(2) }.\n"
                                  "c(2).\n"
                                  "c(9) :- ok.\n"
                                  "c(3).\n"
                                  "g(2) :- f(2).\n"
                                  "c(4).\n"
                                  "ok :- #false: .\n"
                                  "#show.\n");
        }
        SECTION("condlit_dedup") {
            // Z only occurs in facts, so all elements are equal and output once
            grd.parse(R"(
                #show.
                d(1..3). { x }. y :- not x.
                h :- x : d(Z), not y.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "{ x }.\n"
                                  "y :- not x.\n"
                                  "h :- #false: not y, not x.\n"
                                  "#show.\n");
        }
        SECTION("condlit_dedup_rec") {
            // the same with a recursive conclusion
            grd.parse(R"(
                #show.
                d(1..3). { x }. y :- not x.
                h :- x : d(Z), not y.
                x :- h, y.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "{ x }.\n"
                                  "y :- not x.\n"
                                  "x :- h; y.\n"
                                  "h :- x: not y.\n"
                                  "#show.\n");
        }
        SECTION("double_negation_arithmetic") {
            // terms in doubly negated literals are evaluated once their variables are bound
            grd.parse(R"(
                #show.
                q(1..2). p(1). {p(4)}.
                b(X) :- not not p(X*X), q(X).
                n(N) :- N = #count { X: not not p(X/1), q(X) }.
                c :- not p(X*X) : q(X), X < 2.
                d :- not p(X*X+1) : q(X).
            )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(1).\n"
                                  "q(1).\n"
                                  "q(2).\n"
                                  "{ p(4) }.\n"
                                  "b(1).\n"
                                  "b(2) :- not not p(4).\n"
                                  "n(1).\n"
                                  "d.\n"
                                  "#show.\n");
        }
        SECTION("condlit_bug") {
            // NOTE: a must not be decided before grounding, so that a, b, c,
            // and d form one recursive component
            grd.parse(R"(
                #show.
                e(1).
                a :- e(X).
                a :- d.

                b :- a.
                { c } :- b.

                d :- ID=1; c: X=ID+0.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "e(1).\n"
                                  "a.\n"
                                  "b.\n"
                                  "{ c }.\n"
                                  "d :- c: .\n"
                                  "#show.\n");
        }
        SECTION("disjunction") {
            grd.parse(R"(
                #show.
                { q(1..2) }.
                { p(1..3) }.

                a(2,2).
                p(2).

                a(X,Y) : p(Y) :- q(X).

                b(X,Y) :- a(X,Y).

                a(X) : X>10 :- q(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a(2,2).\n"
                                  "p(2).\n"
                                  "{ q(1) }.\n"
                                  "{ q(2) }.\n"
                                  "#false :- q(1).\n"
                                  "#false :- q(2).\n"
                                  "{ p(1) }.\n"
                                  "{ p(3) }.\n"
                                  "a(1,2); a(1,1): p(1); a(1,3): p(3) :- q(1).\n"
                                  "#true :- q(2).\n"
                                  "b(2,2).\n"
                                  "b(1,2) :- a(1,2).\n"
                                  "b(1,1) :- a(1,1).\n"
                                  "b(1,3) :- a(1,3).\n"
                                  "#show.\n");
        }
        SECTION("disjunction_same_signature") {
            // NOTE: both elements of the disjunction have to update the
            // aggregate and the constraint
            grd.parse(R"(
                #show.
                { a(1,y) }.
                :- #count { Y : a(2,Y) } = 0.
                a(1,y) | a(2,y) :- #sum { 1,Y : a(2,Y); 2 : a(1,Y) } != 2.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ a(1,y) }.\n"
                                  "a(1,y); a(2,y) :- #sum+ { 2: a(1,y); 1,y: a(2,y) } != 2.\n"
                                  " :- #sum+ { 1,y: a(2,y) } = 0.\n"
                                  "#show.\n");
        }
        SECTION("disjunction_undefined") {
            // NOTE: like empty pools, undefined terms remove the rule for
            // plain elements but only the element for conditional ones
            grd.parse(R"(
                #show.
                { c(a;1) }.
                h(X+1) | -h(X) | b :- c(X).
                h(X+1) : #true | -h(X) | b :- c(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ c(a); c(1) }.\n"
                                  "h(2); -h(1); b :- c(1).\n"
                                  "-h(a); b :- c(a).\n"
                                  "h(2); -h(1); b :- c(1).\n"
                                  "#show.\n");
        }
        SECTION("project_classical_negation") {
            grd.parse("#show. -p(1,2). { q(1..2) }. a(X) :- q(X), -p(X,Y).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "-p(1,2).\n"
                                  "{ q(1) }.\n"
                                  "{ q(2) }.\n"
                                  "a(1) :- q(1).\n"
                                  "#show.\n");
        }
        SECTION("hd_aggr") {
            grd.parse(R"(
                #show.
                c(1..3).
                {a(X) : c(X)} >= 2.
                {b(X) : c(X)} >= 4.

                aa(X) :- a(X).
                bb(X) :- b(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c(1).\n"
                                  "c(2).\n"
                                  "c(3).\n"
                                  "#sum+ { 1,0,a(1): a(1); 1,0,a(2): a(2); 1,0,a(3): a(3) } >= 2.\n"
                                  "aa(1) :- a(1).\n"
                                  "aa(2) :- a(2).\n"
                                  "aa(3) :- a(3).\n"
                                  "#sum+ { 1,0,b(1): b(1); 1,0,b(2): b(2); 1,0,b(3): b(3) } >= 4.\n"
                                  "#show.\n");
        }
        SECTION("bd_aggr") {
            grd.parse(R"(
                #show.
                d(1..5).
                { p(X) : d(X) }.
                a(X) :- d(X), 3 <= #sum { 1,Y: p(Y), Y < X } <= 4.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "d(4).\n"
                                  "d(5).\n"
                                  "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "{ p(3) }.\n"
                                  "{ p(4) }.\n"
                                  "{ p(5) }.\n"
                                  "a(4) :- 3 <= #sum+ { 1,1: p(1); 1,2: p(2); 1,3: p(3) } <= 4.\n"
                                  "a(5) :- 3 <= #sum+ { 1,1: p(1); 1,2: p(2); 1,3: p(3); 1,4: p(4) } <= 4.\n"
                                  "#show.\n");
        }
        SECTION("bd_aggr") {
            grd.parse(R"(
                #show.
                d(1..5).
                m(3).
                a(X) :- d(X), #sum { 1,Y: d(Y), Y < X } >= B, m(B).
                b(X) :- d(X), not #sum { 1,Y: d(Y), Y < X } < 3.
                c(X) :- d(X), not not #sum { 1,Y: d(Y), Y < X } >= 3.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "m(3).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "d(4).\n"
                                  "d(5).\n"
                                  "a(4).\n"
                                  "a(5).\n"
                                  "b(4).\n"
                                  "b(5).\n"
                                  "c(4).\n"
                                  "c(5).\n"
                                  "#show.\n");
        }
        SECTION("bd_aggr_neg_no_cond") {
            // the aggregates have elements without conditions, which used to
            // ignore the negation
            grd.parse(R"(
                #show.
                d(1..3).
                a :- d(Y), not #count { Y } = 1.
                b :- d(Y), not #count { Y } != 1.
                c :- d(Y), not 1 < #count { Y } < 3.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "b.\n"
                                  "c.\n"
                                  "#show.\n");
        }
        SECTION("bd_aggr_no_cond") {
            // aggregates whose elements have no conditions are evaluated
            // directly: sums ignore duplicate tuples and non-numeric weights,
            // sum+ ignores negative weights, and elements with undefined
            // weights are dropped
            grd.parse(R"(
                #show.
                d(1..3). d(a).
                s1(X) :- d(X), X < #sum { 1,a; 2,b; X,c }.
                s2(X) :- d(X), #sum+ { -X,a; X,b; 1,c } = 3.
                s3(X) :- d(X), #count { a; b; X } >= 3.
                s4(X) :- d(X), #sum { X,a; 1,b } != 2.
                s5(X) :- d(X), #sum { X,a; 1,a } = 1.
                s6(X) :- d(X), #sum { X+1,b; 1,c } < 3.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(a).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "s1(1).\n"
                                  "s1(2).\n"
                                  "s1(3).\n"
                                  "s2(2).\n"
                                  "s3(1).\n"
                                  "s3(2).\n"
                                  "s3(3).\n"
                                  "s4(a).\n"
                                  "s4(2).\n"
                                  "s4(3).\n"
                                  "s5(a).\n"
                                  "s5(1).\n"
                                  "s6(a).\n"
                                  "#show.\n");
        }
        SECTION("aggr_rec") {
            grd.parse(R"(
                #show.
                d(1..2).
                s(1..2).
                a(1,0).
                { a(X,T) : d(X) } >= 1 :- { a(X,T-1) : d(X) } >= 1, s(T).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a(1,0).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "s(1).\n"
                                  "s(2).\n"
                                  "#sum+ { 1,0,a(1,1): a(1,1); 1,0,a(2,1): a(2,1) } >= 1.\n"
                                  "#sum+ { 1,0,a(1,2): a(1,2); 1,0,a(2,2): a(2,2) } >= 1"
                                  " :- #sum+ { 1,0,a(1,1): a(1,1); 1,0,a(2,1): a(2,1) } >= 1.\n"
                                  "#show.\n");
        }
        SECTION("aggr_rec") {
            grd.parse(R"(
                #show.
                company(c1;c2;c3;c4).
                owns(c1,c2,60;c1,c3,20;c2,c3,35;c3,c4,51).

                controls(X,Y) :- #sum+ {
                    S: owns(X,Y,S);
                    S,Z: controls(X,Z), owns(Z,Y,S) } > 50, company(X), company(Y), X!=Y.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "company(c1).\n"
                                  "company(c2).\n"
                                  "company(c3).\n"
                                  "company(c4).\n"
                                  "owns(c1,c2,60).\n"
                                  "owns(c1,c3,20).\n"
                                  "owns(c2,c3,35).\n"
                                  "owns(c3,c4,51).\n"
                                  "controls(c1,c2).\n"
                                  "controls(c3,c4).\n"
                                  "controls(c1,c3).\n"
                                  "controls(c1,c4).\n"
                                  "#show.\n");
        }
        SECTION("aggr_rec") {
            grd.parse(R"(
                #show.
                node(a;b;c;d;e).
                edge(a,c).
                edge(b,c;b,e).
                edge(c,d;c,e).

                reach(V) :- node(V), not edge(*,V).
                reach(V) :- node(V), #count { U: reach(U), edge(U,V) } >= 2.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "edge(a,c).\n"
                                  "node(a).\n"
                                  "node(b).\n"
                                  "node(c).\n"
                                  "node(d).\n"
                                  "node(e).\n"
                                  "edge(b,c).\n"
                                  "edge(b,e).\n"
                                  "edge(c,d).\n"
                                  "edge(c,e).\n"
                                  "reach(a).\n"
                                  "reach(b).\n"
                                  "reach(c).\n"
                                  "reach(e).\n"
                                  "#show.\n");
        }
        SECTION("aggr_neg_rec") {
            // negated aggregates are only grounded once all their elements are gathered
            grd.parse("#show. a :- not #count { 1: b } >= 1. b :- a.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "b :- a.\n"
                                  "a :- not #sum+ { 1,1: b } >= 1.\n"
                                  "#show.\n");
        }
        SECTION("aggr_neg_neg_rec") {
            // doubly negated aggregates are matched once, so each rule is
            // instantiated only once
            grd.parse(R"(
                #show.
                {q(1..2)}.
                h(X) :- q(X).
                a(X) :- not not #count{Y : h(Y)} >= 2, h(X).
                h(4) :- a(1).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ q(1) }.\n"
                                  "{ q(2) }.\n"
                                  "h(1) :- q(1).\n"
                                  "h(2) :- q(2).\n"
                                  "h(4) :- a(1).\n"
                                  "a(1) :- not not #sum+ { 1,1: h(1); 1,2: h(2); 1,4: h(4) } >= 2; h(1).\n"
                                  "a(2) :- not not #sum+ { 1,1: h(1); 1,2: h(2); 1,4: h(4) } >= 2; h(2).\n"
                                  "a(4) :- not not #sum+ { 1,1: h(1); 1,2: h(2); 1,4: h(4) } >= 2; h(4).\n"
                                  "#show.\n");
        }
        SECTION("full_index_shared") {
            // the matchers of q(Z,Z) in both instantiators of the last rule
            // share an index, which the first one fills past the atoms the
            // second one has to consider in the next generation
            grd.parse("q(1,2). q(Y,Y) :- q(Y,Z). r(W,Z) :- q(W,1); q(Z,Z). q(2,1) :- r(1,1).");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "q(1,2).\n"
                                  "q(1,1).\n"
                                  "r(1,1).\n"
                                  "q(2,1).\n"
                                  "q(2,2).\n"
                                  "r(2,1).\n"
                                  "r(1,2).\n"
                                  "r(2,2).\n"
                                  "#show q/2.\n"
                                  "#show r/2.\n"
                                  "#show.\n");
        }
        SECTION("projection_dependency") {
            // the projected positions of s(_,_,_) are distinct variables, so
            // s(1..2,2,1) unifies with it and p(X) has to wait for s/3
            // NOTE: e is external so that q can be derived
            grd.parse("d(1..2). p(X) :- d(X); s(_,_,_). s(1..2,2,1) :- not q. q :- p(X), e. #external e.");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "#external e. [false]\n"
                                  "s(1,2,1) :- not q.\n"
                                  "s(2,2,1) :- not q.\n"
                                  "p(1) :- s(*,*,*).\n"
                                  "p(2) :- s(*,*,*).\n"
                                  "q :- p(*); e.\n"
                                  "#show d/1.\n"
                                  "#show e/0.\n"
                                  "#show q/0.\n"
                                  "#show s/3.\n"
                                  "#show p/1.\n"
                                  "#show.\n");
        }
        SECTION("projection_late_facts") {
            // b(*) is projected while b(0) and b(1) are not yet facts, so the
            // conditional literal depends on X and the constraint must not
            // stop after the instance for X=0
            grd.parse("d(0..1). c(1). b(W) :- d(W); b(W) : x. b(W) :- not b(W+1); d(W). b(1) :- #false : b(Y). "
                      ":- c(X) : b(Z); d(X).");
            REQUIRE(grd.ground(params) == GroundResult::unsatisfiable);
            REQUIRE(buf.view() == "c(1).\n"
                                  "d(0).\n"
                                  "d(1).\n"
                                  "b(0) :- not b(1).\n"
                                  "b(1) :- not b(2).\n"
                                  "b(0).\n"
                                  "b(1).\n"
                                  " :- .\n"
                                  "#show c/1.\n"
                                  "#show d/1.\n"
                                  "#show b/1.\n"
                                  "#show.\n");
        }
        SECTION("projection_late_facts_negative") {
            // same as above but the stale projection b(X,*) is used in a
            // negative literal of a plain constraint; its atoms are facts
            // because all atoms of b/2 are
            auto aopts = opts;
            aopts.project_anonymous = true;
            auto agrd = Control::Grounder{log, *store, aopts, gopts, *out};
            agrd.parse("d(0..2). b(W,0) :- d(W), W<2; b(W,0) : x. b(W,0) :- not b(W+1,0); d(W), W<2. "
                       "b(1,0) :- #false : d(Y), b(Y,_). :- d(X); not b(X,_).");
            REQUIRE(agrd.ground(params) == GroundResult::unsatisfiable);
            REQUIRE(buf.view() == "d(0).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "b(0,0) :- not b(1,0).\n"
                                  "b(1,0) :- not b(2,0).\n"
                                  "b(0,0).\n"
                                  "b(1,0).\n"
                                  " :- .\n"
                                  "#show d/1.\n"
                                  "#show b/2.\n"
                                  "#show.\n");
        }
        SECTION("projection_late_facts_steps") {
            // the projection b(X,*) becomes stale in step a, its atoms are
            // facts when used in step b, and in step c a choice adds a
            // non-fact source atom while the upgraded atoms stay facts
            auto param_a = Input::ProgramParamVec{{store->string("a"), {}}};
            auto param_b = Input::ProgramParamVec{{store->string("b"), {}}};
            auto param_c = Input::ProgramParamVec{{store->string("c"), {}}};
            grd.parse(R"(
                #program a.
                d(0..2).
                b(W,0) :- d(W), W<2; b(W,0) : x.
                b(W,0) :- not b(W+1,0); d(W), W<2.
                b(1,0) :- #false : d(Y), b(Y,_).
                #program b.
                e(X) :- d(X); b(X,_).
                #program c.
                { b(2,1) }.
                f(X) :- d(X); b(X,_).
                #show.)");
            REQUIRE(grd.ground(param_a) == GroundResult::ok);
            REQUIRE(grd.ground(param_b) == GroundResult::ok);
            REQUIRE(grd.ground(param_c) == GroundResult::ok);
            REQUIRE(buf.view() == "d(0).\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "b(0,0) :- not b(1,0).\n"
                                  "b(1,0) :- not b(2,0).\n"
                                  "b(0,0).\n"
                                  "b(1,0).\n"
                                  "#show.\n"
                                  "e(0).\n"
                                  "e(1).\n"
                                  "{ b(2,1) }.\n"
                                  "f(0).\n"
                                  "f(1).\n"
                                  "f(2) :- b(2,*).\n");
        }
        SECTION("gc_facts") {
            // facts are reference counted and survive garbage collection
            // before grounding
            grd.parse("#show. f(g(1)). h(\"s\").");
            auto res = store->gc(false).value();
            REQUIRE(std::get<2>(res) == 0);
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "f(g(1)).\nh(\"s\").\n#show.\n");
        }
        SECTION("param_facts") {
            // the facts of a parametrized part are output once although
            // they are added again for each grounded instance
            auto param = [&](int32_t num) {
                return Input::ProgramParamVec{{store->string("p"), {SymbolStore::num(num)}}};
            };
            grd.parse(R"(
                #program p(k).
                f.
                a(k).
                #show.)");
            REQUIRE(grd.ground(param(1)) == GroundResult::ok);
            REQUIRE(grd.ground(param(2)) == GroundResult::ok);
            REQUIRE(grd.ground(param(2)) == GroundResult::ok);
            REQUIRE(buf.view() == "f.\n"
                                  "a(1).\n"
                                  "#show.\n"
                                  "a(2).\n");
        }
        SECTION("undefined_removed") {
            // negative literals over atoms that cannot be derived are
            // removed before grounding but their terms are still checked:
            // the undefined V+1 drops the rules whether or not the
            // predicate has atoms yet, the defined k+1 does not
            auto param = [&](int32_t num) {
                return Input::ProgramParamVec{{store->string("p"), {SymbolStore::num(num)}}};
            };
            grd.parse(R"(
                #program p(k).
                r(k,1,2).
                { q(k) } :- V = #min { 2 : s }; not r(k,V+1,1).
                { t } :- V = #min { 2 : s }; not u(V+1).
                { w(k) } :- not u(k+1).
                #show q/1.
                #show t/0.
                #show w/1.)");
            REQUIRE(grd.ground(param(0)) == GroundResult::ok);
            REQUIRE(grd.ground(param(1)) == GroundResult::ok);
            REQUIRE(buf.view() == "r(0,1,2).\n"
                                  "{ w(0) }.\n"
                                  "#show w/1.\n"
                                  "#show.\n"
                                  "r(1,1,2).\n"
                                  "{ w(1) }.\n");
        }
        SECTION("format_constant") {
            // constants and parameters in format strings of facts are
            // replaced before formatting
            grd.parse(R"(
                #const a = 1.
                #program p(k).
                s(f"{a} {k}").
                s(f"{(-a,f(a))}").)");
            auto param = Input::ProgramParamVec{{store->string("p"), {SymbolStore::num(2)}}};
            REQUIRE(grd.ground(param) == GroundResult::ok);
            REQUIRE(buf.view() == "s(\"(-1,f(1))\").\n"
                                  "s(\"1 2\").\n"
                                  "#show s/1.\n"
                                  "#show.\n");
        }
        SECTION("gc_param_index") {
            // the indices of the parameter bases are allocated per ground
            // call; collecting afterward must not mark them (in address
            // sanitizer builds, this reads freed memory otherwise)
            grd.parse(R"(
                #program p(a,b,c).
                { t(a,b,0) }.
                t(a,b,c) :- t(a,b,X).
                #show.)");
            auto param = Input::ProgramParamVec{
                {store->string("p"), {SymbolStore::num(1), SymbolStore::num(2), SymbolStore::num(3)}},
            };
            REQUIRE(grd.ground(param) == GroundResult::ok);
            std::ignore = store->gc(false);
            REQUIRE(buf.view() == "{ t(1,2,0) }.\n"
                                  "t(1,2,3) :- t(1,2,0).\n"
                                  "t(1,2,3) :- t(1,2,3).\n"
                                  "#show.\n");
        }
        SECTION("bd_aggr_dom") {
            auto param_a = Input::ProgramParamVec{{store->string("a"), {}}};
            auto param_b = Input::ProgramParamVec{{store->string("b"), {}}};
            grd.parse(R"(
                #program a.
                { a }.
                #program b.
                b :- { a } >= 1.
                #show.)");
            REQUIRE(grd.ground(param_a) == GroundResult::ok);
            REQUIRE(grd.ground(param_b) == GroundResult::ok);
            REQUIRE(buf.view() == "{ a }.\n"
                                  "#show.\n"
                                  "b :- #sum+ { 1,0,a: a } >= 1.\n");
        }
        SECTION("rec") {
            grd.parse(R"(
                #show.
                #const n = 10.

                % initial prime
                prime(1,2).

                % mark prime and all its multiples as sieved
                sieve(I,X) :- prime(I,X).
                sieve(I,Z) :- prime(I,X), sieve(I,Y), Z=X+Y<=n.

                % mark numbers not sieved by prime
                % (ignoring numbers smaller than the prime)
                nsieve(I,Z) :- prime(I,X), sieve(I,Y), Z=Y+(1..X-1)<=n.

                % mark all primes sieved so far
                % (ignoring numbers smaller than the prime)
                rec_sieve(I,X) :- sieve(I,X).
                rec_sieve(I,Y) :- prime(I,X), rec_sieve(I-1,Y), Y>=X.

                % mark all primes not sieved so far
                rec_nsieve(1,X) :- nsieve(1,X).
                rec_nsieve(I,X) :- nsieve(I,X), rec_nsieve(I-1,X).

                % mark the consecutive prefix that has been sieved
                sieved_prefix(I,X) :- prime(I,X).
                sieved_prefix(I,X) :- sieved_prefix(I,X-1), rec_sieve(I,X).

                % mark the first non sieved number as prime
                prime(I+1,X) :- sieved_prefix(I,X-1), rec_nsieve(I,X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view().find("prime(1,2).") != std::string_view::npos);
            REQUIRE(buf.view().find("prime(2,3).") != std::string_view::npos);
            REQUIRE(buf.view().find("prime(3,5).") != std::string_view::npos);
            REQUIRE(buf.view().find("prime(4,7).") != std::string_view::npos);
            REQUIRE(buf.view().find("prime(5") == std::string_view::npos);
        }
        SECTION("rec") {
            grd.parse(R"(
                #show.
                char_to_digit(X,X) :- X=0..9.

                digit(Y-1,Y,D) :- char(C,Y), char_to_digit(C,D), Y > 0.

                pos(A) :- digit(X,Y,A).

                sign(X, 1) :- char(p,X).
                sign(X,-1) :- char(m,X).

                num_1(X,Y,A)      :- digit(X,Y,A), not pos(X).
                num_1(X,Z,10*A+B) :- num_1(X,Y,A), digit(Y,Z,B).
                num(X,Y,A)        :- num_1(X,Y,A), not pos(Y+1).

                par_expr(Y-1,Z+1,A) :- char(o,Y), expr(Y,Z,A), char(c,Z+1), Y >= 0.

                sign_expr(Y-1,Z,A*S) :- par_expr(Y,Z,A), sign(Y,S), Y > 0.
                sign_expr(Y-1,Z,A*S) :- num(Y,Z,A),      sign(Y,S), Y > 0.

                expr(0,Y,A)   :- num(0,Y,A).
                expr(X,Y,A)   :- char(o,X), num(X,Y,A).
                expr(X,Y,A)   :- par_expr(X,Y,A).
                expr(X,Y,A)   :- sign_expr(X,Y,A).
                expr(X,Z,A+B) :- expr(X,Y,A), sign_expr(Y,Z,B).

                cmp(Y-1,A)   :- char(g,Y), num(Y,N,A), Y > 0.
                cmp(Y-1,A*S) :- char(g,Y), sign(Y+1,S), num(Y+1,N,A), Y > 0.

                eq(A,A) :- expr(0,Y,A), cmp(Y,A).
                lt(A,B) :- expr(0,Y,A), cmp(Y,B), A < B.
                gt(A,B) :- expr(0,Y,A), cmp(Y,B), A > B.

                char(p,1). char(0,2). char(m,3). char(o,4). char(o,5). char(6,6).
                char(m,7). char(7,8). char(p,9). char(3,10). char(p,11). char(o,12).
                char(4,13). char(c,14). char(c,15). char(m,16). char(2,17). char(p,18).
                char(o,19). char(p,20). char(0,21). char(c,22). char(c,23). char(p,24).
                char(2,25). char(m,26). char(o,27). char(p,28). char(1,29). char(c,30).
                char(g,31). char(m,32). char(4,33).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view().find("cmp(30,-4).") != std::string_view::npos);
            REQUIRE(buf.view().find("cmp(") == buf.view().rfind("cmp("));
        }
        SECTION("assign") {
            grd.parse(R"(
                #show.
                d(1..5).
                p(X) :- X = #sum {Y: d(Y)}.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "d(4).\n"
                                  "d(5).\n"
                                  "p(15).\n"
                                  "#show.\n");
        }
        SECTION("interval_unmatchable") {
            // the left-hand side does not provide variables
            grd.parse(R"(
                #show.
                p(X,Y) :- Y=1..2, X=-1..1, X+Y=1..2.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(0,1).\n"
                                  "p(1,1).\n"
                                  "p(-1,2).\n"
                                  "p(0,2).\n"
                                  "#show.\n");
        }
        SECTION("assign_rec") {
            grd.parse(R"(
                #show.
                d(1..5).
                s(1..3).
                p(1..5,0).
                p(X,T) :- X = #sum {Y: p(Y,T-1); Z: d(Z)}, s(T).
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "d(4).\n"
                                  "d(5).\n"
                                  "s(1).\n"
                                  "s(2).\n"
                                  "s(3).\n"
                                  "p(1,0).\n"
                                  "p(2,0).\n"
                                  "p(3,0).\n"
                                  "p(4,0).\n"
                                  "p(5,0).\n"
                                  "p(15,1) :- #sum { 1; 2; 3; 4; 5 } = 15.\n"
                                  "p(15,2) :- #sum { 1; 2; 3; 4; 5; 15: p(15,1) } = 15.\n"
                                  "p(15,3) :- #sum { 1; 2; 3; 4; 5; 15: p(15,2); 30: p(30,2) } = 15.\n"
                                  "p(30,2) :- #sum { 1; 2; 3; 4; 5; 15: p(15,1) } = 30.\n"
                                  "p(30,3) :- #sum { 1; 2; 3; 4; 5; 15: p(15,2); 30: p(30,2) } = 30.\n"
                                  "p(45,3) :- #sum { 1; 2; 3; 4; 5; 15: p(15,2); 30: p(30,2) } = 45.\n"
                                  "p(60,3) :- #sum { 1; 2; 3; 4; 5; 15: p(15,2); 30: p(30,2) } = 60.\n"
                                  "#show.\n");
        }
        SECTION("assign_rec_max") {
            // values of maximum aggregates are ordered descending
            grd.parse(R"(
                #show.
                #external x.
                p(K) :- K=0..1; W = #max { 1: x; -1: p(J), J<K }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "#external x. [false]\n"
                                  "p(0) :- #max { 1: x } = 1.\n"
                                  "p(0) :- #max { 1: x } = #inf.\n"
                                  "p(1) :- #max { 1: x; -1: p(0) } = 1.\n"
                                  "p(1) :- #max { 1: x; -1: p(0) } = #inf.\n"
                                  "p(1) :- #max { 1: x; -1: p(0) } = -1.\n"
                                  "#show.\n");
        }
        SECTION("hd_aggr_fact_heads") {
            // elements whose heads are facts count for sure, so the guard stops the recursion
            grd.parse(R"(
                #show.
                d(1..3).
                q(1).
                q(3).
                1 { q(V8) : d(V8); q(V7+1) } 1 :- q(V7).
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() ==
                    "q(1).\n"
                    "q(3).\n"
                    "d(1).\n"
                    "d(2).\n"
                    "d(3).\n"
                    "1 <= #sum+ { 1,0,q(1): q(1); 1,0,q(2): q(2); 1,0,q(3): q(3) } <= 1.\n"
                    "1 <= #sum+ { 1,0,q(1): q(1); 1,0,q(2): q(2); 1,0,q(3): q(3); 1,0,q(4): q(4) } <= 1.\n"
                    "#show.\n");
        }
        SECTION("hd_aggr_neutral") {
            // elements with neutral weights do not change the value but their
            // heads can still be chosen
            grd.parse(R"(
                #show.
                p(0).
                #sum { 0 : a; X : b : p(X); 1 : c } = 1.
                #min { #sup : d } = #sup.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(0).\n"
                                  "#sum { 0: a; 0: b; 1: c } = 1.\n"
                                  "#min { #sup: d } = #sup.\n"
                                  "#show.\n");
        }
        SECTION("hd_aggr_unguarded_weight") {
            // heads of elements with invalid weights cannot be chosen
            grd.parse(R"(
                #show.
                p(a;-1;0).
                #sum { X : x(X) : p(X) }.
                #sum+ { X : y(X) : p(X) }.
                #min { X : z(X) : p(X) }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(a).\n"
                                  "p(-1).\n"
                                  "p(0).\n"
                                  "{ x(-1) }.\n"
                                  "{ x(0) }.\n"
                                  "{ y(0) }.\n"
                                  "{ z(a) }.\n"
                                  "{ z(-1) }.\n"
                                  "{ z(0) }.\n"
                                  "#show.\n");
        }
        SECTION("hd_aggr_unguarded_undefined_head") {
            // heads that cannot be evaluated drop their element only
            grd.parse(R"(
                #show.
                q(0;1;a).
                #count { 0 : p(1/X); 1 : r(X) } :- q(X).
                #count { 0 : s(X+1) : q(X) }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "q(0).\n"
                                  "q(1).\n"
                                  "q(a).\n"
                                  "{ r(0) }.\n"
                                  "{ r(1) }.\n"
                                  "{ r(a) }.\n"
                                  "{ p(1) }.\n"
                                  "{ s(1) }.\n"
                                  "{ s(2) }.\n"
                                  "#show.\n");
        }
        SECTION("bd_theory_elems") {
            grd.parse(R"(
                #show.
                #theory t {
                  t {
                    + : 1, binary, left;
                    - : 2, unary
                  };
                  &p/0: t, {<}, t, any

                }.
                c.
                d(1..3).
                a :- &p { -X+1: d(X); 1: c; : c; 1 : a; : a } < 5.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c.\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "a :- &p { ((-1)+1); ((-2)+1); ((-3)+1); 1; 1: a; : ; : a } < 5.\n"
                                  "#show.\n");
        }
        SECTION("bd_theory_rec_neg") {
            // negative conditions are evaluated once the component is complete,
            // so both theory atoms are the same
            grd.parse(R"(
                #show.
                #theory t {
                  t { + : 1, binary, left };
                  &a/0: t, any
                }.
                d(1).
                r(1,1) :- &a { 1 : not r(1,3) }.
                r(1,X+1) :- d(X); &a { 1 : not r(1,3) }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "r(1,2) :- &a { 1 }.\n"
                                  "r(1,1) :- &a { 1 }.\n"
                                  "#show.\n");
        }
        SECTION("bd_theory_rec_neg_later") {
            // the rules form refined components of the same component, which
            // only depend negatively on each other, so the conditions are
            // evaluated once the atoms of both are complete
            grd.parse(R"(
                #show.
                #theory t {
                  t { + : 1, binary, left };
                  &a/0: t, any
                }.
                d(1..2).
                q(2) :- d(V); &a { W : d(W), not q(V) }.
                q(1) :- d(V); &a { W : d(W), not q(V) }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "q(1) :- &a { 1: not q(1); 2: not q(1) }.\n"
                                  "q(1) :- &a { 1: not q(2); 2: not q(2) }.\n"
                                  "q(2) :- &a { 1: not q(1); 2: not q(1) }.\n"
                                  "q(2) :- &a { 1: not q(2); 2: not q(2) }.\n"
                                  "#show.\n");
        }
        SECTION("bd_theory_sign") {
            grd.parse(R"(
                #show.
                #theory t {
                  t {
                    + : 1, binary, left;
                    - : 2, unary
                  };
                  &p/0: t, {<}, t, any

                }.
                a :- &p.
                b :- not &p.
                c :- not not &p.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a :- &p.\n"
                                  "b :- not &p.\n"
                                  "c :- not not &p.\n"
                                  "#show.\n");
        }
        SECTION("bd_theory_rec") {
            grd.parse(R"(
                #show.
                #theory t {
                  t {
                    + : 1, binary, left;
                    - : 2, unary
                  };
                  &p/0: t, {<}, t, any

                }.
                d(1..3).
                c.
                b(X) :- a(X).
                a(X) :- &p { -X+1: b(X); X: c } < 5, d(X).
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c.\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "b(1) :- a(1).\n"
                                  "b(2) :- a(2).\n"
                                  "b(3) :- a(3).\n"
                                  "a(1) :- &p { ((-1)+1): b(1); 1 } < 5.\n"
                                  "a(2) :- &p { ((-2)+1): b(2); 2 } < 5.\n"
                                  "a(3) :- &p { ((-3)+1): b(3); 3 } < 5.\n"
                                  "#show.\n");
        }
        SECTION("hd_theory_elems") {
            grd.parse(R"(
                #show.
                #theory t {
                  t {
                    + : 1, binary, left;
                    - : 2, unary
                  };
                  &p/0: t, {<}, t, any

                }.
                c.
                d(1..3).
                &p { -X+1: d(X); 1: c; : c } < 5.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c.\n"
                                  "d(1).\n"
                                  "d(2).\n"
                                  "d(3).\n"
                                  "&p { ((-1)+1); ((-2)+1); ((-3)+1); 1; :  } < 5.\n"
                                  "#show.\n");
        }
        SECTION("theory_elems_unique") {
            // elements form a set keeping the first occurrence of each (grouped by tuple)
            grd.parse(R"(
                #show.
                #theory t {
                  t { + : 1, binary, left };
                  &p/0: t, any
                }.
                { a; b }.
                &p { x; 1+1; x; x : a; X : X=1..2; x : a; X : X=2..3; 1+1; x }.
                c :- &p { y; y : b; y; y : b }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ a; b }.\n"
                                  "&p { x; x: a; (1+1); 1; 2; 3 }.\n"
                                  "c :- &p { y; y: b }.\n"
                                  "#show.\n");
        }
        SECTION("theory_undefined_name") {
            // instances whose atom name cannot be evaluated are dropped, also
            // under negation
            grd.parse(R"(
                #show.
                #theory t { t {}; &a/1: t, any }.
                d(0..1).
                &a(1/X) { X } :- d(X).
                h(X) :- d(X), not &a(2/X) { X }.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(0).\n"
                                  "d(1).\n"
                                  "&a(1) { 1 }.\n"
                                  "h(1) :- not &a(2) { 1 }.\n"
                                  "#show.\n");
        }
        SECTION("hd_theory_cond") {
            grd.parse(R"(
                #show.
                #theory t {
                  t {
                    + : 1, binary, left;
                    - : 2, unary
                  };
                  &p/0: t, {<}, t, any

                }.
                c.
                { a(1..3) }.
                &p { -X+1: a(X); X: c } < 5 :- a(X).
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "c.\n"
                                  "{ a(1) }.\n"
                                  "{ a(2) }.\n"
                                  "{ a(3) }.\n"
                                  "&p { ((-1)+1): a(1); 1 } < 5 :- a(1).\n"
                                  "&p { ((-2)+1): a(2); 2 } < 5 :- a(2).\n"
                                  "&p { ((-3)+1): a(3); 3 } < 5 :- a(3).\n"
                                  "#show.\n");
        }
        SECTION("minimize") {
            grd.parse(R"(
                #show.
                {p(1..3)}.
                #minimize {X,p: p(X); a; 0 }.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == " :~ . [0].\n"
                                  "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "{ p(3) }.\n"
                                  " :~ p(1). [1,p].\n"
                                  " :~ p(2). [2,p].\n"
                                  " :~ p(3). [3,p].\n"
                                  "#show.\n");
        }
        SECTION("heuristic") {
            grd.parse(R"(
                #show.
                {p(1,0,true)}.
                {p(2,0,level)}.
                p(3,1,init).
                { q(1..3) }.
                #heuristic q(W): p(W,P,T). [W@P,T])");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(3,1,init).\n"
                                  "{ p(1,0,true) }.\n"
                                  "{ p(2,0,level) }.\n"
                                  "{ q(1) }.\n"
                                  "{ q(2) }.\n"
                                  "{ q(3) }.\n"
                                  "#heuristic q(3). [3@1,init]\n"
                                  "#heuristic q(1): p(1,0,true). [1@0,true]\n"
                                  "#heuristic q(2): p(2,0,level). [2@0,level]\n"
                                  "#show.\n");
        }
        SECTION("edge") {
            grd.parse(R"(
                #show.
                p(1).
                {p(2..3)}.
                #edge (X,X+1): p(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(1).\n"
                                  "{ p(2) }.\n"
                                  "{ p(3) }.\n"
                                  "#edge (1,2).\n"
                                  "#edge (2,3): p(2).\n"
                                  "#edge (3,4): p(3).\n"
                                  "#show.\n");
        }
        SECTION("edge_delayed") {
            // the condition is output after the edges that do not depend on
            // the conditional literal
            grd.parse(R"(
                #show.
                {p(1..2)}.
                d(1..2).
                #edge (Z+1,Z) : d(Z), d(X), p(W) : d(W), W < X.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "d(1).\n"
                                  "d(2).\n"
                                  "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "#edge (2,1).\n"
                                  "#edge (3,2).\n"
                                  "#edge (2,1): #false: not p(1).\n"
                                  "#edge (3,2): #false: not p(1).\n"
                                  "#show.\n");
        }
        SECTION("directive_atom_binds") {
            // the atoms of heuristic and project directives bind variables
            // that conditional literals in their conditions use
            grd.parse(R"(
                #show.
                {p(1..2)}.
                #heuristic p(X): p(Y) : Y < X, p(Y). [X,level]
                #project p(X): #count { Y : p(Y), Y < X } = 0.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "#heuristic p(1). [1,level]\n"
                                  "#heuristic p(2): #false: p(1), not p(1). [2,level]\n"
                                  "#project p(1).\n"
                                  "#project p(2): #sum+ { 1,1: p(1) } = 0.\n"
                                  "#show.\n");
        }
        SECTION("external") {
            grd.parse(R"(#show.
                         {a(1..2)}.
                         #external et(X) : a(X). [true]
                         #external ef(X) : a(X). [false]
                         #external ec(X) : a(X). [free]
                         #external en(X) : a(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ a(1) }.\n"
                                  "{ a(2) }.\n"
                                  "#external et(1): a(1). [true]\n"
                                  "#external et(2): a(2). [true]\n"
                                  "#external ef(1): a(1). [false]\n"
                                  "#external ef(2): a(2). [false]\n"
                                  "#external ec(1): a(1). [free]\n"
                                  "#external ec(2): a(2). [free]\n"
                                  "#external en(1): a(1). [false]\n"
                                  "#external en(2): a(2). [false]\n"
                                  "#show.\n");
        }
        SECTION("show") {
            grd.parse(R"(
                #show.
                {p(1..3)}.
                #show a.
                #show X: p(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "#show a.\n"
                                  "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "{ p(3) }.\n"
                                  "#show 1: p(1).\n"
                                  "#show 2: p(2).\n"
                                  "#show 3: p(3).\n"
                                  "#show.\n");
        }
        SECTION("show_sig") {
            grd.parse(R"(
                a.
                b.
                #show a/0.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a.\n"
                                  "b.\n"
                                  "#show a/0.\n"
                                  "#show.\n");
        }
        SECTION("show_nothing") {
            grd.parse(R"(
                a.
                b.
                #show.
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "a.\n"
                                  "b.\n"
                                  "#show.\n");
        }
        SECTION("bug-index-sequence") {
            grd.parse(R"(
                true(V) :- set(V).
                set(1) :- not true(2).
                set(2) :- not true(1).
                set(3) :- true(1).
                set(3) :- true(2).
                )");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "set(1) :- not true(2).\n"
                                  "set(2) :- not true(1).\n"
                                  "true(1) :- set(1).\n"
                                  "true(2) :- set(2).\n"
                                  "set(3) :- true(1).\n"
                                  "set(3) :- true(2).\n"
                                  "true(3) :- set(3).\n"
                                  "#show true/1.\n"
                                  "#show set/1.\n"
                                  "#show.\n");
        }
        SECTION("project") {
            grd.parse(R"(
                #show.
                {a; p(1..3); q(2..4)}.
                #project a.
                #project b.
                #project p(X): q(X).)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "{ a }.\n"
                                  "{ p(1) }.\n"
                                  "{ p(2) }.\n"
                                  "{ p(3) }.\n"
                                  "{ q(2) }.\n"
                                  "{ q(3) }.\n"
                                  "{ q(4) }.\n"
                                  "#project a.\n"
                                  "#project p(2): q(2).\n"
                                  "#project p(3): q(3).\n"
                                  "#show.\n");
        }
        SECTION("project signature") {
            grd.parse(R"(
                #show.
                {a}.
                #external e.
                #project a/0.
                #project e/0.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "#external e. [false]\n"
                                  "{ a }.\n"
                                  "#project a.\n"
                                  "#project e.\n"
                                  "#show.\n");
        }
        SECTION("simple_aggr") {
            grd.parse(R"(
                #show.
                p(Y) :- X=10, Y = #sum { X: X=11; Z: Z=2; Z: Z=3 }.)");
            REQUIRE(grd.ground(params) == GroundResult::ok);
            REQUIRE(buf.view() == "p(5).\n"
                                  "#show.\n");
        }
        SECTION("fstring") {
            using SV = std::vector<std::string>;
            auto ground = [&store](std::string_view prg) {
                auto opts = Input::RewriteOptions{};
                auto gopts = Control::GroundOptions{};
                auto log = Logger{};
                log.set_level(LogLevel::error);
                auto buf = Util::OutputBuffer{};
                auto out = Output::make_text_output(buf);
                auto grd = Control::Grounder{log, *store, opts, gopts, *out};
                auto params = Input::ProgramParamVec{{store->string("base"), {}}};
                grd.parse(R"(
                    p(12345).
                    p(590438524098504958203485230458025823455).
                    x(p(f("x", y))).
                    x("xyz").
                    y(abc).
                    z(0x3042).
                    z(0x301).
                    z(0x41).
                )");
                grd.parse(prg);
                REQUIRE(grd.ground(params) == GroundResult::ok);
                auto res = SV{};
                for (auto line : buf.view() | std::views::split('\n') |
                                     std::views::filter([](auto sv) { return !sv.empty() && sv.front() == 'q'; })) {
                    res.emplace_back();
                    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                    res.back().insert(res.back().end(), line.begin() + 3, line.end() - 3);
                }
                std::ranges::sort(res);
                return res;
            };
            // numbers
            REQUIRE(ground(R"(q(f"{X}") :- p(X).)") == SV{
                                                           "12345",
                                                           "590438524098504958203485230458025823455",
                                                       });
            REQUIRE(ground(R"(q(f"{X:b}") :- p(X).)") ==
                    SV{
                        "11000000111001",
                        "1101111000011001001010010110010011001000000110010111011000111101011001000000010101110111000010"
                        "00101111011111000000100110011011111",
                    });
            REQUIRE(ground(R"(q(f"{X:o}") :- p(X).)") == SV{
                                                             "30071",
                                                             "6741445131144031354365440127341057370046337",
                                                         });
            REQUIRE(ground(R"(q(f"{X:d}") :- p(X).)") == SV{
                                                             "12345",
                                                             "590438524098504958203485230458025823455",
                                                         });
            REQUIRE(ground(R"(q(f"{X:x}") :- p(X).)") == SV{
                                                             "1bc3252c99032ec7ac80aee117be04cdf",
                                                             "3039",
                                                         });
            REQUIRE(ground(R"(q(f"{X:X}") :- p(X).)") == SV{
                                                             "1BC3252C99032EC7AC80AEE117BE04CDF",
                                                             "3039",
                                                         });
            REQUIRE(ground(R"(q(f"{X:#x}") :- p(X).)") == SV{
                                                              "0x1bc3252c99032ec7ac80aee117be04cdf",
                                                              "0x3039",
                                                          });
            REQUIRE(ground(R"(q(f"{X:0=+55,}") :- p(X;-X).)") ==
                    SV{
                        "+00,000,000,000,000,000,000,000,000,000,000,000,012,345",
                        "+00,590,438,524,098,504,958,203,485,230,458,025,823,455",
                        "-00,000,000,000,000,000,000,000,000,000,000,000,012,345",
                        "-00,590,438,524,098,504,958,203,485,230,458,025,823,455",
                    });
            REQUIRE(ground(R"(q(f"{X:0= #55_x}") :- p(X;-X).)") ==
                    SV{
                        " 0x00_0000_0000_0000_0000_0000_0000_0000_0000_0000_3039",
                        " 0x00_0000_0001_bc32_52c9_9032_ec7a_c80a_ee11_7be0_4cdf",
                        "-0x00_0000_0000_0000_0000_0000_0000_0000_0000_0000_3039",
                        "-0x00_0000_0001_bc32_52c9_9032_ec7a_c80a_ee11_7be0_4cdf",
                    });
            // terms and strings
            REQUIRE(ground(R"(q(f"{X!s}") :- x(X).)") == SV{
                                                             "p(f(\\\"x\\\",y))",
                                                             "xyz",
                                                         });
            REQUIRE(ground(R"(q(f"{X!r}") :- x(X).)") == SV{
                                                             "\\\"xyz\\\"",
                                                             "p(f(\\\"x\\\",y))",
                                                         });
            // alignment
            REQUIRE(ground(R"(q(f"{X:.^7}") :- y(X).)") == SV{"..abc.."});
            REQUIRE(ground(R"(q(f"{X:.<7}") :- y(X).)") == SV{"abc...."});
            REQUIRE(ground(R"(q(f"{X:.>7}") :- y(X).)") == SV{"....abc"});
            REQUIRE(ground(R"(q(f"{X:.^8}") :- y(X).)") == SV{"..abc..."});
            // character
            REQUIRE(ground(R"(q(f"{X:c}") :- z(X).)") == SV{"A", "́", "あ"});
            // accessors
            REQUIRE(ground(R"(q(f"{X[0][0].name}") :- X=f(g(h(1))).)") == SV{"h"});
            // nested terms
            REQUIRE(ground(R"(q(f"x{f"{Y-1:0=5}":*^10}z") :- Y=0.)") == SV{"x**-0001***z"});
            // subsitution
            REQUIRE(ground(R"(q(f"{X}") :- X=1.)") == SV{"1"});
        }
    }
    // Note: the current implementation takes two iterations to clean up everything
    auto res = store->gc(true).value();
    REQUIRE(std::get<0>(res) == 0); // no owners
    REQUIRE(std::get<1>(res) == 0); // no symbols
}

#ifndef __EMSCRIPTEN__
TEST_CASE("grounder_concurrent_gc") {
    // NOTE: each program creates symbols that are only held by the grounder,
    // big numbers computed or matched during grounding, and looks them up
    // again in later instantiations; in stress builds, which collect garbage
    // whenever the grounder yields, each program fails under the address
    // sanitizer if the structure named by its section is not marked
    auto const programs = std::vector<std::pair<char const *, char const *>>{
        {
            "mixed",
            "n(0..30). "
            "p(X,f(X*1000000000000)) :- n(X). "
            "q(Y) :- p(X,-Y), X < 20. "
            "q(f(Y)) :- p(X,Y), X < 20. "
            "r(X) :- n(X), #sum { Y,Z : p(Y,Z), Y < X } > 10. "
            "s(X) :- n(X), #count { Y : q(Y) } >= X. "
            "t(X) :- n(X), X < 25, not u(X). "
            "u(X) :- n(X), X > 5, not t(X). "
            "c(X) :- n(X), X < 10, p(Y,f(Y*1000000000000)) : n(Y), Y < X, t(Y). "
            "{ e(X,g(X+1000000000000)) : n(X), X < 4 }. "
            "m(X,Y) :- n(X), Y = #max { Z : e(Z,_), Z < X }. "
            "h(X,Y) :- n(X), X < 8, (X,Y) = #sort { Z : n(Z), Z < X }.",
        },
        // the values bound by matching are only held by the index
        {
            "matcher index",
            "k(1). p(1,1000000000001). t(0). "
            "t(X+1) :- t(X), X < 6, k(K), p(K,Z+1), W = Z*2, W > X.",
        },
        {
            "body aggregate",
            "q(0). c(1). n(1..6). "
            "q(X) :- c(C), n(X), #sum { Y*1000000000000,Y : q(Y) } >= (X-1)*C*1000000000000.",
        },
        // NOTE: the interval keeps the rewriting from substituting K
        {
            "stratified body aggregate",
            "d(1..3). { e(Z) } :- d(Z). c(3). r(0). "
            "r(X+1) :- r(X), X < 6, c(C), K = C*1000000000000..C*1000000000000, #sum { Z*K,Z : e(Z) } >= K.",
        },
        {
            "conditional literal",
            "d(1..3). c(1). r(0). "
            "r(X+1) :- r(X), X < 6, c(C), K = C*1000000000000, q(W) : d(Y), W = Y*K, Y <= X. "
            "q(W) :- r(Y), c(C), W = Y*C*1000000000000.",
        },
        {
            "stratified conditional literal",
            "d(1..3). { q(Y) } :- d(Y). c(3). r(0). "
            "r(X+1) :- r(X), X < 6, c(C), K = C*1000000000000, q(Y) : d(Y), Y*K > 0.",
        },
        {
            "stratified sort aggregate",
            "d(1..4). c(1). r(0). "
            "r(X+1) :- r(X), X < 6, c(C), (A,B) = #sort { Z*C*1000000000000 : d(Z) }, A < B.",
        },
        {
            "assignment aggregate",
            "q(0). n(1..6). "
            "q(X) :- n(X), S = #sum { Y*1000000000000,Y : q(Y) }, S >= (X-1)*1000000000000. "
            "m(S) :- S = #max { Y*1000000000000 : q(Y) }.",
        },
        {
            "stratified assignment aggregate",
            "d(1..3). c(1). r(0). "
            "r(X+1) :- r(X), X < 6, c(C), S = #sum { Z*C*1000000000000,Z : d(Z) }, S > X.",
        },
        {
            // NOTE: garbage is collected between the matches of the first
            // literal, while the values bound by it stay in use
            "first matcher",
            "k(1000000000001..1000000000004). d(1..4). "
            "p(K,Y) :- k(K), d(Y), (K*Y,f(K)) != (0,f(0)), K*Y > K. q(K) :- k(K), #count { Y : p(K,Y) } > 2.",
        },
        {
            "head aggregate",
            "d(1000000000001..1000000000003). q(1..3). { p(X,Y) : q(Y) } :- d(X). r(X) :- p(X,2).",
        },
        {
            "head aggregate condition",
            "d(1..3). c(1). { h(X*1000000000000) : d(X) } :- c(C). r(X) :- h(X).",
        },
        {
            "disjunction",
            "k(1000000000001..1000000000003). d(1..2). a(X*K) : d(X) | b(K) :- k(K). r(X) :- a(X).",
        },
        {
            "theory atom",
            "#theory t { term { }; &t/0 : term, any }. d(1..3). c(1). "
            "&t { Y : d(X), Y = X*1000000000000 } :- c(C).",
        },
        {
            "projection",
            "d(1..3). p(X*1000000000000,X) :- d(X). q(X) :- p(X,_).",
        },
        {
            "computed match",
            "p(2*1000000000001). q(X) :- p(2*X).",
        },
    };
    auto ground = [](char const *prg, SymbolStore &store, std::atomic_bool *grounding) {
        auto opts = Input::RewriteOptions{};
        auto gopts = Control::GroundOptions{};
        auto log = Logger{};
        log.set_level(LogLevel::error);
        auto buf = Util::OutputBuffer{};
        auto out = Output::make_text_output(buf);
        auto grd = Control::Grounder{log, store, opts, gopts, *out};
        grd.parse(prg);
        auto params = Input::ProgramParamVec{{store.string("base"), {}}};
        REQUIRE(grd.ground(params) == GroundResult::ok);
        if (grounding != nullptr) {
            *grounding = false;
        }
        return std::string{buf.view()};
    };
    for (auto const &[name, prg] : programs) {
        DYNAMIC_SECTION(name) {
            auto expected = ground(prg, *make_symbol_store(true, false), nullptr);
            auto store = make_symbol_store(false, true);
            auto grounding = std::atomic_bool{true};
            // NOTE: collections run whenever the grounder yields between
            // instantiations; the pause lets the grounder run several
            // instantiations between collections, stress builds collect at
            // every yield
            auto const pause = std::chrono::microseconds{100};
            auto collector = std::thread{[&] {
                while (grounding) {
                    std::ignore = store->gc(false);
                    std::this_thread::sleep_for(pause);
                }
            }};
            // NOTE: the collector is stopped even if grounding fails
            auto result = std::string{};
            try {
                result = ground(prg, *store, &grounding);
            } catch (...) {
                grounding = false;
                collector.join();
                throw;
            }
            collector.join();
            REQUIRE(result == expected);
        }
    }
}
#endif

} // namespace CppClingo::Test
