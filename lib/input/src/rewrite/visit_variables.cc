#include "visit.hh"

#include <clingo/input/rewrite/visit_variables.hh>

namespace CppClingo::Input {

namespace {

class VisitVariables final : public Visitor {
  public:
    explicit VisitVariables(VarVisitFun fun, VariableContext ctx = VariableContext::all)
        : fun{std::move(fun)}, ctx{ctx} {}

  private:
    using Visitor::do_visit;

    // terms

    void do_visit(TermVariable const &term) const override { fun(term.loc(), term.name()); }

    // theory terms

    void do_visit(TheoryTermVariable const &term) const override { fun(term.loc(), term.name()); }

    // conditional literal

    void do_visit(CondLit const &cond_lit) const override {
        if (ctx == VariableContext::all) {
            visit(cond_lit.cond(), cond_lit.lit());
        }
    }

    // aggregate

    void do_visit(SetAggregateElement const &elem) const override { visit(elem.lit(), elem.cond()); }

    template <bool HasSign> void visit_set_aggregate(SetAggregate<HasSign> const &lit) const {
        if (ctx == VariableContext::all) {
            visit(lit.elems());
        }
        visit(lit.lhs(), lit.rhs());
    }

    void do_visit(HdLitSetAggregate const &lit) const override { visit_set_aggregate(lit); }

    void do_visit(BdLitSetAggregate const &lit) const override { visit_set_aggregate(lit); }

    // theory

    template <bool HasSign> void visit_theory_atom(TheoryAtom<HasSign> const &atom) const {
        if (ctx == VariableContext::all) {
            visit(atom.elems());
        }
        visit(atom.name(), atom.rhs());
    }

    void do_visit(HdLitTheoryAtom const &atom) const override { visit_theory_atom(atom); }

    void do_visit(BdLitTheoryAtom const &atom) const override { visit_theory_atom(atom); }

    // head literal

    void do_visit(HdLitAggregate const &lit) const override {
        if (ctx == VariableContext::all) {
            visit(lit.elems());
        }
        visit(lit.lhs(), lit.rhs());
    }

    // body literal

    void do_visit(BdLitAggregate const &lit) const override {
        if (ctx == VariableContext::all) {
            visit(lit.elems());
        }
        visit(lit.lhs(), lit.rhs());
    }

    void do_visit(BdLitSort const &lit) const override {
        if (ctx == VariableContext::all) {
            visit(lit.elems());
        }
        visit(lit.lhs());
    }

    // statement

    void do_visit(StmOptimize const &stm) const override {
        if (ctx == VariableContext::all) {
            visit(stm.elems());
        }
    }

    void do_visit([[maybe_unused]] StmConst const &stm) const override {}

    VarVisitFun fun;
    VariableContext ctx;
};

} // namespace

void visit_variables(Term const &term, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(term);
}

void visit_variables(TheoryTerm const &term, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(term);
}

void visit_variables(TheoryElement const &term, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(term);
}

void visit_variables(Lit const &lit, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(lit);
}

void visit_variables(CondLit const &lit, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(lit);
}

void visit_variables(SetAggregateElement const &elem, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(elem);
}

void visit_variables(HdLitAggregateElement const &elem, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(elem);
}

void visit_variables(HdLit const &lit, VarVisitFun fun, VariableContext ctx) {
    VisitVariables{std::move(fun), ctx}.visit(lit);
}

void visit_variables(BdLitAggregateElement const &elem, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(elem);
}

void visit_variables(BdLit const &lit, VarVisitFun fun, VariableContext ctx) {
    VisitVariables{std::move(fun), ctx}.visit(lit);
}

void visit_variables(OptimizeElement const &elem, VarVisitFun fun) {
    VisitVariables{std::move(fun)}.visit(elem);
}

void visit_variables(Stm const &stm, VarVisitFun fun, VariableContext ctx) {
    VisitVariables{std::move(fun), ctx}.visit(stm);
}

} // namespace CppClingo::Input
