#include "test.hh"

#include <clingo/input/rewrite/dependency.hh>
#include <clingo/input/rewrite/simplify.hh>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

namespace CppClingo::Input::Test {

namespace {

auto unify_terms(std::string_view a, std::string_view b) -> bool {
    ParseHelper ph;
    auto simplify_term = [&ph](std::string_view str) -> Term {
        auto term = ph.term(str).value();
        auto res = simplify(SimplifyTermFlags::none, ph.ctx(), term);
        REQUIRE(res.state);
        return std::move(res).value.value_or(std::move(term));
    };
    return unify(ph.store(), simplify_term(a), simplify_term(b));
}

//! A builder printing what it gets.
struct Builder : DependencyBuilder {
    void flush() {
        res.emplace_back(oss.str());
        oss.str("");
    }
    void do_param(ProgramParam const &param) override {
        oss << "#program_" << *param.first << "(";
        bool comma = false;
        for (auto const &sym : param.second) {
            if (comma) {
                oss << ", ";
            } else {
                comma = true;
            }
            oss << *sym;
        }
        oss << ").";
        flush();
        // NOTE: like the grounder, record the atom guarding the part
        if (store != nullptr) {
            facts.emplace_back(store->fun_ref(store->string_ref("#program_" + std::string{param.first->view()}),
                                              as_symbol_span(param.second), false));
        }
    }
    void do_meta(std::vector<Stm> const &stms) override {
        for (auto const &stm : stms) {
            oss << stm;
            flush();
        }
    }
    [[nodiscard]] auto do_is_fact(Symbol atom) const -> bool override {
        return std::ranges::find(facts, atom) != facts.end();
    }
    [[nodiscard]] auto do_has_atom(Symbol atom) const -> bool override { return do_is_fact(atom); }
    [[nodiscard]] auto do_has_atoms(Sig const &sig) const -> bool override {
        return std::ranges::any_of(
            facts, [&sig](Symbol atom) { return Sig{atom.name(), atom.args().size(), atom.has_sign()} == sig; });
    }
    void do_fact(std::vector<Symbol> const &facts) override {
        for (auto const &fact : facts) {
            this->facts.emplace_back(fact);
            oss << fact << ".";
            flush();
        }
    }
    auto do_components(Components const &comps) -> GroundResult override {
        for (auto const &ref_comps : comps) {
            oss << "% component";
            flush();
            for (auto const &ref_comp : ref_comps) {
                oss << "% refined component";
                flush();
                for (auto const &stm : ref_comp.stms) {
                    oss << *stm;
                    flush();
                }
            }
        }
        return GroundResult::ok;
    }
    std::ostringstream oss;
    std::vector<std::string> res;
    //! The facts so far including facts of earlier steps.
    std::vector<Symbol> facts;
    //! The store to construct the atoms guarding parts.
    SymbolStore *store = nullptr;
};

} // namespace

TEST_CASE("dependency") {
    SECTION("unify variable") {
        REQUIRE(unify_terms("X", "Y"));
        REQUIRE(unify_terms("X", "a"));
        REQUIRE(unify_terms("X", "f(Y)"));
        REQUIRE(!unify_terms("X", "f(X)"));
        REQUIRE(unify_terms("X", "(Y,)"));
        REQUIRE(!unify_terms("X", "(X,)"));
        REQUIRE(unify_terms("X", "-X"));
        REQUIRE(unify_terms("X", "|X|"));
        REQUIRE(unify_terms("X", "X+X"));
        REQUIRE(unify_terms("X", "1*X+0"));
        CHECK(!unify_terms("X", "1*X+1"));
    }
    SECTION("unify symbol") {
        REQUIRE(unify_terms("f(x)", "f(X)"));
        REQUIRE(!unify_terms("f(x)", "g(X)"));
        REQUIRE(unify_terms("(x,)", "(X,)"));
        REQUIRE(!unify_terms("(x,)", "(x,X,)"));
        REQUIRE(unify_terms("x", "x"));
        REQUIRE(!unify_terms("x", "y"));
        REQUIRE(unify_terms("1", "-X"));
        REQUIRE(unify_terms("1", "~X"));
        REQUIRE(unify_terms("-1", "-X"));
        REQUIRE(unify_terms("1", "|X|"));
        REQUIRE(!unify_terms("-1", "|X|"));
        REQUIRE(unify_terms("4", "2*X+2"));
        REQUIRE(!unify_terms("1", "2*X+2"));
        REQUIRE(unify_terms("1", "X*X"));
    }
    SECTION("unify tuple") {
        REQUIRE(unify_terms("(X,)", "(X,)"));
        REQUIRE(unify_terms("(X,)", "(Y,)"));
        REQUIRE(!unify_terms("(x,)", "(y,)"));
        REQUIRE(!unify_terms("(X,)", "-X"));
        REQUIRE(!unify_terms("(X,)", "|X|"));
        REQUIRE(!unify_terms("(X,)", "X*X"));
        REQUIRE(!unify_terms("(X,)", "1*X+1"));
    }
    SECTION("unify function") {
        REQUIRE(unify_terms("f(X)", "f(X)"));
        REQUIRE(unify_terms("f(X)", "f(Y)"));
        REQUIRE(!unify_terms("f(x)", "f(y)"));
        REQUIRE(!unify_terms("f(x)", "g(x)"));
        REQUIRE(!unify_terms("f(X)", "-X"));
        REQUIRE(!unify_terms("f(X)", "|X|"));
        REQUIRE(!unify_terms("f(X)", "X*X"));
        REQUIRE(!unify_terms("f(X)", "1*X+1"));
    }
    SECTION("unify absolute") {
        REQUIRE(unify_terms("|X|", "|X|"));
        REQUIRE(unify_terms("|X|", "|Y|"));
        REQUIRE(unify_terms("|X|", "|X+1|"));
        REQUIRE(unify_terms("|X|", "|Y+1|"));
        REQUIRE(unify_terms("|X|", "-X"));
        REQUIRE(unify_terms("|X|", "-Y"));
        REQUIRE(unify_terms("|X|", "X+1"));
        REQUIRE(unify_terms("|X|", "Y+1"));
        REQUIRE(unify_terms("|X|", "X*X"));
        REQUIRE(unify_terms("|X|", "Y*Y"));
    }
    SECTION("unify binary") {
        REQUIRE(unify_terms("2*X", "3*X"));
        REQUIRE(unify_terms("2*X", "3*Y"));
        REQUIRE(unify_terms("(-1*X,X)", "(-X,5)"));
        REQUIRE(unify_terms("(-1*X,X)", "(--X,0)"));
        REQUIRE(!unify_terms("(-1*X,X)", "(--X,1)"));
        REQUIRE(unify_terms("(2*X+1,X)", "(3*X+2,-1)"));
        REQUIRE(!unify_terms("(2*X+1,X)", "(3*X+2,1)"));
        REQUIRE(unify_terms("(2*X,X,Y)", "(4*Y,4,2)"));
        REQUIRE(unify_terms("(4*X,X,Y)", "(2*Y,2,4)"));
        REQUIRE(!unify_terms("(2*X,X,Y)", "(4*Y,2,5)"));
        REQUIRE(!unify_terms("(4*X,X,Y)", "(2*Y,5,2)"));
        REQUIRE(!unify_terms("(X,X+1)", "(a,X+1)"));
        REQUIRE(!unify_terms("2*X", "4*Y+1"));
        REQUIRE(unify_terms("2*X", "4*Y+2"));
    }
    SECTION("unify unary") {
        REQUIRE(unify_terms("-X", "-Y"));
        REQUIRE(unify_terms("-X", "-X"));
        REQUIRE(unify_terms("-X", "--X"));
        REQUIRE(unify_terms("~X", "~Y"));
        REQUIRE(unify_terms("~X", "~X"));
        REQUIRE(unify_terms("~X", "~~X"));
        REQUIRE(!unify_terms("~X", "a"));
        REQUIRE(unify_terms("-X", "a"));
        REQUIRE(unify_terms("(-X,X)", "(a,-a)"));
        REQUIRE(!unify_terms("(-X,X)", "(-a,-a)"));
        REQUIRE(unify_terms("-X", "f(Y)"));
        REQUIRE(unify_terms("(-X,X)", "(f(Y),-f(1))"));
        REQUIRE(!unify_terms("(-X,X)", "(f(Y),f(1))"));
        REQUIRE(!unify_terms("-f(X)", "f(Y)"));
        REQUIRE(unify_terms("--f(X)", "f(Y)"));
        REQUIRE(!unify_terms("~X", "f(Y)"));
        REQUIRE(unify_terms("(X,X,Y)", "(f,-Y,-f)"));
        REQUIRE(!unify_terms("(X,X,Y)", "(f,-Y,f)"));
        REQUIRE(unify_terms("(X,-Y,Y)", "(-f,X,f)"));
    }
    SECTION("unify bindings") {
        REQUIRE(unify_terms("(A,A,B,B,c)", "(X,Y,Y,X,X)"));
        REQUIRE(!unify_terms("(A,A,B,B,c,X)", "(X,Y,Y,X,X,d)"));
        REQUIRE(unify_terms("(A,A,B,B,X)", "(X,Y,Y,X,c)"));
        REQUIRE(!unify_terms("(A,B,f(A))", "(B,A,B)"));
        REQUIRE(!unify_terms("(X,Y,f(Z))", "(Y,Z,X)"));
    }
    SECTION("analyze1") {
        ParseHelper ph;
        std::vector<Stm> stms;
        stms.emplace_back(opt_value(ph.statement("y.")));
        stms.emplace_back(opt_value(ph.statement("a :- x, y.")));
        stms.emplace_back(opt_value(ph.statement("x :- a.")));
        stms.emplace_back(opt_value(ph.statement("b :- not c, a.")));
        stms.emplace_back(opt_value(ph.statement("c :- not b.")));
        stms.emplace_back(opt_value(ph.statement("d :- e.")));
        stms.emplace_back(opt_value(ph.statement("e :- d, c.")));
        auto comps = analyze(ph.store(), stms, nullptr);
        REQUIRE(comps.size() == 4);
        REQUIRE(comps[0].size() == 1);
        REQUIRE(comps[0][0].stms.size() == 1);
        REQUIRE(comps[0][0].type == (ComponentType::positive | ComponentType::single_pass));
        REQUIRE(comps[1].size() == 1);
        REQUIRE(comps[1][0].stms.size() == 2);
        REQUIRE(comps[1][0].type == ComponentType::positive);
        REQUIRE(comps[2].size() == 2);
        REQUIRE(comps[2][0].stms.size() == 1);
        REQUIRE(comps[2][0].type == ComponentType::single_pass);
        REQUIRE(comps[2][1].stms.size() == 1);
        REQUIRE(comps[2][1].type == (ComponentType::positive | ComponentType::single_pass));
        REQUIRE(comps[3].size() == 1);
        REQUIRE(comps[3][0].stms.size() == 2);
        REQUIRE(comps[3][0].type == ComponentType::positive);
    }
    SECTION("analyze_aggregate") {
        // types of the refined components (p = positive, s = single_pass);
        // negated aggregates are not split from the definitions of their
        // elements because they are evaluated over all gathered elements
        auto check = [](std::initializer_list<std::string_view> prg) {
            auto ph = ParseHelper{};
            auto stms = std::vector<Stm>{};
            for (auto const &stm : prg) {
                stms.emplace_back(opt_value(ph.statement(stm)));
            }
            auto comps = analyze(ph.store(), stms, nullptr);
            REQUIRE(comps.size() == 1);
            auto res = std::vector<std::string>{};
            for (auto const &comp : comps.front()) {
                auto &type = res.emplace_back();
                if (intersects(comp.type, ComponentType::positive)) {
                    type.push_back('p');
                }
                if (intersects(comp.type, ComponentType::single_pass)) {
                    type.push_back('s');
                }
            }
            return res;
        };
        using V = std::vector<std::string>;
        REQUIRE(check({"p(1) :- #count{X: p(X)} >= 1."}) == V{"p"});
        REQUIRE(check({"p(1) :- not #count{X: p(X)} >= 1."}) == V{""});
        REQUIRE(check({"p(1) :- not 1 <= {p(X)}."}) == V{""});
        REQUIRE(check({"p(1) :- #count{X: p(X)} <= 1."}) == V{""});
        REQUIRE(check({"a :- not #count{1: b} >= 1.", "b :- a."}) == V{""});
        REQUIRE(check({"a :- not 1 <= {b}.", "b :- a."}) == V{""});
    }
    SECTION("analyze_rename") {
        auto ph = ParseHelper{};
        std::vector<Stm> stms;
        stms.emplace_back(opt_value(ph.statement("p(X,a) :- f(X).")));
        stms.emplace_back(opt_value(ph.statement("f(X) :- p(b,X).")));
        REQUIRE(analyze(ph.store(), stms, nullptr).size() == 1);
    }
    SECTION("analyze_program") {
        auto bld = Builder{};
        auto ph = ParseHelper();
        bld.store = &ph.store();
        auto uprg = UnprocessedProgram{};
        uprg.add(ph.store(), opt_value(ph.statement("#show p/2.")));
        uprg.add(ph.store(), opt_value(ph.statement("#program p(a).")));
        uprg.add(ph.store(), opt_value(ph.statement("p(a).")));
        uprg.add(ph.store(), opt_value(ph.statement("p(b).")));
        uprg.add(ph.store(), opt_value(ph.statement("p(X,a) :- f(X).")));
        uprg.add(ph.store(), opt_value(ph.statement("f(c).")));
        auto prg = Program{ph.ctx().options()};
        prg.join(ph.logger(), ph.store(), uprg);
        std::ignore = prg.analyze(ph.store(), {ProgramParam{ph.store().string("p"), {ph.store().num(Number(1))}}}, bld);
        REQUIRE(bld.res == std::vector<std::string>{"#show p/2.", "p(b).", "f(c).", "#program_p(1).", "% component",
                                                    "% refined component", "p($0) :- #program_p($0).", "% component",
                                                    "% refined component", "p(X,$0) :- #program_p($0); f(X)."});
    }
    SECTION("prune_bodies") {
        // literals over facts, including facts of earlier steps (r) and rules
        // that become facts (e), and literals over atoms that cannot be
        // derived (u/1, v) are decided before the dependency analysis, so that
        // b and p do not form a recursive component
        auto bld = Builder{};
        auto ph = ParseHelper();
        bld.facts.emplace_back(ph.store().fun_ref(ph.store().string_ref("r"), {}, false));
        auto uprg = UnprocessedProgram{};
        for (auto const *stm : {
                 "p(a).",
                 "c(1).",
                 "e :- p(a), r.",
                 "b(X) :- c(X), p(a), not not e.",
                 "d(X) :- c(X), not p(a).",
                 "p(X) :- b(X).",
                 "f :- not r.",
                 "h(X) :- c(X), u(X).",
                 "k(X) :- c(X), not u(X), not p(b), not v.",
                 "#show g : p(a), v.",
             }) {
            uprg.add(ph.store(), opt_value(ph.statement(stm)));
        }
        auto prg = Program{ph.ctx().options()};
        prg.join(ph.logger(), ph.store(), uprg);
        std::ignore = prg.analyze(ph.store(), {ProgramParam{ph.store().string("base"), {}}}, bld);
        REQUIRE(bld.res == std::vector<std::string>{"p(a).", "c(1).", "e.", "% component", "% refined component",
                                                    "b(X) :- c(X).", "% component", "% refined component",
                                                    "p(X) :- b(X).", "% component", "% refined component",
                                                    "k(X) :- c(X); not p(b)."});
    }
}

} // namespace CppClingo::Input::Test
