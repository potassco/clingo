#include "test.hh"

#include <clingo/input/rewrite/compute_bounds.hh>
#include <clingo/input/rewrite/simplify.hh>

#include <catch2/catch_test_macros.hpp>

namespace CppClingo::Input::Test {

namespace {

//! Compute bounds and simplify if they are unsatisfiable (like the rewrite pipeline).
auto cb_stm(char const *str, bool simp = true) -> std::string {
    ParseHelper ph;
    auto stm = ph.statement(str);
    if (!stm) {
        return "<failed>";
    }
    auto [state, res] = compute_bounds(ph.ctx(), *stm);
    auto res_stm = std::move(res).value_or(*stm);
    if (!state && simp) {
        auto [state_simp, res_simp] = simplify(ph.ctx(), res_stm);
        return to_str(std::move(res_simp).value_or(res_stm));
    }
    return to_str(res_stm);
}

} // namespace

TEST_CASE("compute_bounds") {
    // rule bodies
    REQUIRE(cb_stm("h :- X>1; X<=2.") == "h :- X=2.");
    REQUIRE(cb_stm("h :- X>=1; X<=3.") == "h :- X=1..3.");
    REQUIRE(cb_stm("h :- X>=1; X<=5, X>=3, X<=7.") == "h :- X=3..5.");
    REQUIRE(cb_stm("h :- X>=1; X<=5, X=3..7.") == "h :- X=3..5.");
    REQUIRE(cb_stm("h :- p(X),-0x80000000<=X, X<=0x2147483648.") ==
            "h :- p(X); -2147483648<=X; X=-2147483648..142929835592.");
    REQUIRE(cb_stm("h :- X>=0; X+Y=6; -3*X+Y=2.") == "h :- X=1; X+Y=6; -3*X+Y=2; Y=5.");
    // inequalities whose variables cancel
    REQUIRE(cb_stm("h :- X=0..3; X>X.") == "#true.");
    REQUIRE(cb_stm("h :- X=0..3; X>X.", false) == "h :- X=0..3; X>X; #false; X=0..3.");
    REQUIRE(cb_stm("h :- X=0..3; X+1>X+2.") == "#true.");
    REQUIRE(cb_stm("h :- X+0=X+1.") == "#true.");
    REQUIRE(cb_stm("h :- p(X): X+1<=X.") == "h.");
    REQUIRE(cb_stm("h :- X=0..3; X+1>=X.") == "h :- X=0..3; X+1>=X.");
    // bounds implied by intervals are not added
    REQUIRE(cb_stm("h :- X+1=1..3.") == "h :- X+1=1..3.");
    REQUIRE(cb_stm("h :- 2*X=1..7.") == "h :- 2*X=1..7.");
    REQUIRE(cb_stm("h :- Y=1..Y; X<Y.") == "h :- Y=1..Y; X<Y.");
    REQUIRE(cb_stm("h :- 1=1..Y; p(Y).") == "h :- 1=1..Y; p(Y).");
    REQUIRE(cb_stm("h :- X+1=1..3; X<=5.") == "h :- X+1=1..3.");
    REQUIRE(cb_stm("h :- X+1=1..3; X>1.") == "h :- X+1=1..3; X=2.");
    REQUIRE(cb_stm("h :- X+1=1..3; X>5.") == "#true.");

    // body literals
    REQUIRE(cb_stm("h :- X>=0; p(X): X+Y=6, -3*X+Y=2.") == "h :- X>=0; p(X): X+Y=6, -3*X+Y=2, X=1, Y=5.");
    REQUIRE(cb_stm("h :- X>=0; #count { X: X+Y=6, -3*X+Y=2 } >= 1.") ==
            "h :- X>=0; #count { X: X+Y=6, -3*X+Y=2, X=1, Y=5 } >= 1.");
    REQUIRE(cb_stm("h :- X>=0; &count { X: X+Y=6, -3*X+Y=2 } >= 1.") ==
            "h :- X>=0; &count { X: X+Y=6, -3*X+Y=2, X=1, Y=5 } >= 1.");
    REQUIRE(cb_stm("h :- p(X): X>2, X<1.") == "h.");
    REQUIRE(cb_stm("h :- p(X): X>2, X<1.", false) == "h :- p(X): X>2, X<1, #false, X=3..0.");
    REQUIRE(cb_stm("h :- X>2; X<1; p(X).", false) == "h :- X>2; X<1; p(X); #false; X=3..0.");
    REQUIRE(cb_stm("h :- X>2; X<1; p(X).") == "#true.");
    REQUIRE(cb_stm("h :- not p(X): X>2, X<1.") == "h.");

    // head literals
    REQUIRE(cb_stm("p(X): X>2, X<1; q :- r.") == "q :- r.");
    REQUIRE(cb_stm("q; p(X): X>2, X<1 :- r.") == "q :- r.");
    REQUIRE(cb_stm("q; p(X): X>=1, X<=2 :- r.") == "q; p(X): X=1..2 :- r.");
    REQUIRE(cb_stm("p(X): X+Y=6, -3*X+Y=2 :- X>=0.") == "p(X): X+Y=6, -3*X+Y=2, X=1, Y=5 :- X>=0.");
    REQUIRE(cb_stm("#count { X: p(X): X+Y=6, -3*X+Y=2 } >= 1 :- X>=0.") ==
            "#count { X: p(X): X+Y=6, -3*X+Y=2, X=1, Y=5 } >= 1 :- X>=0.");
    REQUIRE(cb_stm("&count { X: X+Y=6, -3*X+Y=2 } >= 1 :- X>=0.") ==
            "&count { X: X+Y=6, -3*X+Y=2, X=1, Y=5 } >= 1 :- X>=0.");

    // bounds of nested contexts after a variable whose bounds are not strengthened
    REQUIRE(cb_stm("h :- A=1..2; p(Z): A+Z>=3, A+Z<=3.") == "h :- A=1..2; p(Z): A+Z>=3, A+Z<=3, Z=1..2.");

    // negated variables might be bound to functions, which negate to functions
    REQUIRE(cb_stm("h :- d(Y); 1<=-Y.") == "h :- d(Y); 1<=-Y.");
    REQUIRE(cb_stm("h :- d(Y); 1<=-Y; Y>=-10.") == "h :- d(Y); 1<=-Y; Y>=-10.");
    REQUIRE(cb_stm("h :- d(Y); d(Z); -Y=Z; Z>=1.") == "h :- d(Y); d(Z); -Y=Z; Z>=1.");
    REQUIRE(cb_stm("h :- d(Y); 1<=-Y; Y<=5.") == "h :- d(Y); 1<=-Y; Y<=-1.");
    REQUIRE(cb_stm("h :- d(Y); 1<=-Y; Y+0<=5.") == "h :- d(Y); 1<=-Y; Y+0<=5; Y<=-1.");
    REQUIRE(cb_stm("h :- 1<=-Y; -Y<=3.") == "h :- 1<=-Y; -Y<=3; Y=-3..(-1).");
    REQUIRE(cb_stm("h :- -Y<=Z; Z<=3.") == "h :- -Y<=Z; Z<=3; Y>=-3.");

    // statements
    REQUIRE(cb_stm("#heuristic a(X): X>=1; X<=3. [level@1,true]") == "#heuristic a(X): X=1..3. [level@1,true]");
    REQUIRE(cb_stm("#edge (X,Y): X>=1; X<=3.") == "#edge (X,Y): X=1..3.");
    REQUIRE(cb_stm("#external p(X): X>=1; X<=3. [true]") == "#external p(X): X=1..3. [true]");
    REQUIRE(cb_stm("#project p(X): X>=1; X<=3.") == "#project p(X): X=1..3.");
    REQUIRE(cb_stm("#show p(X): X>=1; X<=3.") == "#show p(X): X=1..3.");
    REQUIRE(cb_stm(":~ X>=1; X<=3. [1,X]") == " :~ X=1..3. [1,X]");
}

} // namespace CppClingo::Input::Test
