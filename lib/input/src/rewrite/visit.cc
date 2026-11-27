#include "visit.hh"

#include <variant>

namespace CppClingo::Input {

namespace {

//! Visit the active alternative of a variant.
template <class V> void visit_variant(Visitor const &vis, V const &var) {
    std::visit([&vis](auto const &x) { vis.visit(x); }, var);
}

} // namespace

// term

void Visitor::do_visit([[maybe_unused]] Projection const &term) const {
}

void Visitor::do_visit(Argument const &arg) const {
    visit_variant(*this, arg);
}

void Visitor::do_visit(ArgumentTuple const &tuple) const {
    visit(tuple.elems());
}

void Visitor::do_visit(TupleElement const &elem) const {
    visit_variant(*this, elem);
}

void Visitor::do_visit(FormatFieldExpression const &field) const {
    visit(field.lhs());
}

void Visitor::do_visit([[maybe_unused]] FormatFieldLiteral const &field) const {
}

void Visitor::do_visit(FormatField const &field) const {
    visit_variant(*this, field);
}

void Visitor::do_visit(Term const &term) const {
    visit_variant(*this, term);
}

void Visitor::do_visit([[maybe_unused]] TermSymbol const &term) const {
}

void Visitor::do_visit([[maybe_unused]] TermVariable const &term) const {
}

void Visitor::do_visit(TermFunction const &term) const {
    visit(term.pool());
}

void Visitor::do_visit(TermTuple const &term) const {
    visit(term.pool());
}

void Visitor::do_visit(TermAbs const &term) const {
    visit(term.pool());
}

void Visitor::do_visit(TermFormatString const &term) const {
    visit(term.elems());
}

void Visitor::do_visit(TermUnary const &term) const {
    visit(term.rhs());
}

void Visitor::do_visit(TermBinary const &term) const {
    visit(term.lhs(), term.rhs());
}

// theory

void Visitor::do_visit(UnparsedElement const &elem) const {
    visit(elem.term());
}

void Visitor::do_visit(TheoryTerm const &term) const {
    visit_variant(*this, term);
}

void Visitor::do_visit(TheoryTermUnparsed const &term) const {
    visit(term.elems());
}

void Visitor::do_visit([[maybe_unused]] TheoryTermSymbol const &term) const {
}

void Visitor::do_visit([[maybe_unused]] TheoryTermVariable const &term) const {
}

void Visitor::do_visit(TheoryTermTuple const &term) const {
    visit(term.elems());
}

void Visitor::do_visit(TheoryTermFunction const &term) const {
    visit(term.args());
}

void Visitor::do_visit(TheoryRGuard const &guard) const {
    visit(guard.term());
}

void Visitor::do_visit(TheoryElement const &elem) const {
    visit(elem.tuple(), elem.cond());
}

// literal

void Visitor::do_visit(Lit const &lit) const {
    visit_variant(*this, lit);
}

void Visitor::do_visit([[maybe_unused]] LitBool const &lit) const {
}

void Visitor::do_visit(LitComparison const &lit) const {
    visit(lit.lhs(), lit.rhs());
}

void Visitor::do_visit(LitSymbolic const &lit) const {
    visit(lit.term());
}

void Visitor::do_visit(CondLit const &lit) const {
    visit(lit.lit(), lit.cond());
}

void Visitor::do_visit(SetAggregateElement const &elem) const {
    visit(elem.lit(), elem.cond());
}

// head literal

void Visitor::do_visit(HdLit const &lit) const {
    visit_variant(*this, lit);
}

void Visitor::do_visit(HdLitSimple const &lit) const {
    visit(lit.lit());
}

void Visitor::do_visit(HdLitDisjunctionElement const &elem) const {
    visit_variant(*this, elem);
}

void Visitor::do_visit(HdLitDisjunction const &lit) const {
    visit(lit.elems());
}

void Visitor::do_visit(HdLitSetAggregate const &lit) const {
    visit(lit.elems());
    visit(lit.lhs(), lit.rhs());
}

void Visitor::do_visit(HdLitAggregateElement const &elem) const {
    visit(elem.tuple(), elem.lit(), elem.cond());
}

void Visitor::do_visit(HdLitAggregate const &lit) const {
    visit(lit.lhs(), lit.elems(), lit.rhs());
}

void Visitor::do_visit(HdLitTheoryAtom const &lit) const {
    visit(lit.name(), lit.elems(), lit.rhs());
}

// body literal

void Visitor::do_visit(BdLit const &lit) const {
    visit_variant(*this, lit);
}

void Visitor::do_visit(BdLitSimple const &lit) const {
    visit(lit.lit());
}

void Visitor::do_visit(BdLitConjunction const &lit) const {
    visit(lit.lit());
}

void Visitor::do_visit(BdLitSetAggregate const &lit) const {
    visit(lit.elems());
    visit(lit.lhs(), lit.rhs());
}

void Visitor::do_visit(BdLitAggregateElement const &elem) const {
    visit(elem.tuple(), elem.cond());
}

void Visitor::do_visit(BdLitAggregate const &lit) const {
    visit(lit.lhs(), lit.elems(), lit.rhs());
}

void Visitor::do_visit(BdLitSort const &lit) const {
    visit(lit.lhs(), lit.elems());
}

void Visitor::do_visit(BdLitTheoryAtom const &lit) const {
    visit(lit.name(), lit.elems(), lit.rhs());
}

// statement

void Visitor::do_visit(Stm const &stm) const {
    visit_variant(*this, stm);
}

void Visitor::do_visit(StmRule const &stm) const {
    visit(stm.head(), stm.body());
}

void Visitor::do_visit(OptimizeTuple const &tuple) const {
    visit(tuple.weight(), tuple.prio(), tuple.terms());
}

void Visitor::do_visit(OptimizeElement const &elem) const {
    visit(elem.tuple(), elem.cond());
}

void Visitor::do_visit(StmOptimize const &stm) const {
    visit(stm.elems());
}

void Visitor::do_visit(StmWeakConstraint const &stm) const {
    visit(stm.body(), stm.tuple());
}

void Visitor::do_visit(StmShow const &stm) const {
    visit(stm.term(), stm.body());
}

void Visitor::do_visit(StmProject const &stm) const {
    visit(stm.atom(), stm.body());
}

void Visitor::do_visit(StmExternal const &stm) const {
    visit(stm.atom(), stm.body(), stm.type());
}

void Visitor::do_visit(Edge const &edge) const {
    visit(edge.src(), edge.dst());
}

void Visitor::do_visit(StmEdge const &stm) const {
    visit(stm.edges(), stm.body());
}

void Visitor::do_visit(StmHeuristic const &stm) const {
    visit(stm.atom(), stm.body(), stm.weight(), stm.prio(), stm.type());
}

void Visitor::do_visit([[maybe_unused]] StmTheory const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmShowNothing const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmShowSig const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmProjectSig const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmDefined const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmScript const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmInclude const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmProgram const &stm) const {
}

void Visitor::do_visit(StmConst const &stm) const {
    visit(stm.value());
}

void Visitor::do_visit([[maybe_unused]] StmParts const &stm) const {
}

void Visitor::do_visit([[maybe_unused]] StmComment const &stm) const {
}

} // namespace CppClingo::Input
