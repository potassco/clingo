#include "transform.hh"

#include <variant>

namespace CppClingo::Input {

namespace {

//! Transform the active alternative of a variant.
template <class V> auto transform_variant(Transformer const &trans, V const &var) -> std::optional<V> {
    return std::visit(
        [&trans](auto const &x) -> std::optional<V> {
            if (auto ret = trans.transform(x); ret.has_value()) {
                return V{std::move(ret).value()};
            }
            return std::nullopt;
        },
        var);
}

} // namespace

// term

auto Transformer::do_transform([[maybe_unused]] Projection const &term) const -> std::optional<Projection> {
    return std::nullopt;
}

auto Transformer::do_transform(Argument const &arg) const -> std::optional<Argument> {
    return transform_variant(*this, arg);
}

auto Transformer::do_transform(ArgumentTuple const &tuple) const -> std::optional<ArgumentTuple> {
    return rewrite(tuple, a_elems);
}

auto Transformer::do_transform(TupleElement const &elem) const -> std::optional<TupleElement> {
    return transform_variant(*this, elem);
}

auto Transformer::do_transform(FormatFieldExpression const &field) const -> std::optional<FormatFieldExpression> {
    return rewrite(field, a_lhs);
}

auto Transformer::do_transform([[maybe_unused]] FormatFieldLiteral const &field) const
    -> std::optional<FormatFieldLiteral> {
    return std::nullopt;
}

auto Transformer::do_transform(FormatField const &field) const -> std::optional<FormatField> {
    return transform_variant(*this, field);
}

auto Transformer::do_transform(Term const &term) const -> std::optional<Term> {
    return transform_variant(*this, term);
}

auto Transformer::do_transform([[maybe_unused]] TermSymbol const &term) const -> std::optional<Term> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] TermVariable const &term) const -> std::optional<Term> {
    return std::nullopt;
}

auto Transformer::do_transform(TermFunction const &term) const -> std::optional<Term> {
    return rewrite(term, a_pool);
}

auto Transformer::do_transform(TermTuple const &term) const -> std::optional<Term> {
    return rewrite(term, a_pool);
}

auto Transformer::do_transform(TermAbs const &term) const -> std::optional<Term> {
    return rewrite(term, a_pool);
}

auto Transformer::do_transform(TermFormatString const &term) const -> std::optional<Term> {
    return rewrite(term, a_elems);
}

auto Transformer::do_transform(TermUnary const &term) const -> std::optional<Term> {
    return rewrite(term, a_rhs);
}

auto Transformer::do_transform(TermBinary const &term) const -> std::optional<Term> {
    return rewrite(term, a_lhs, a_rhs);
}

// theory

auto Transformer::do_transform(UnparsedElement const &elem) const -> std::optional<UnparsedElement> {
    return rewrite(elem, a_term);
}

auto Transformer::do_transform(TheoryTerm const &term) const -> std::optional<TheoryTerm> {
    return transform_variant(*this, term);
}

auto Transformer::do_transform(TheoryTermUnparsed const &term) const -> std::optional<TheoryTerm> {
    return rewrite(term, a_elems);
}

auto Transformer::do_transform([[maybe_unused]] TheoryTermSymbol const &term) const -> std::optional<TheoryTerm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] TheoryTermVariable const &term) const -> std::optional<TheoryTerm> {
    return std::nullopt;
}

auto Transformer::do_transform(TheoryTermTuple const &term) const -> std::optional<TheoryTerm> {
    return rewrite(term, a_elems);
}

auto Transformer::do_transform(TheoryTermFunction const &term) const -> std::optional<TheoryTerm> {
    return rewrite(term, a_args);
}

auto Transformer::do_transform(TheoryRGuard const &guard) const -> std::optional<TheoryRGuard> {
    return rewrite(guard, a_term);
}

auto Transformer::do_transform(TheoryElement const &elem) const -> std::optional<TheoryElement> {
    return rewrite(elem, a_tuple, a_cond);
}

// literal

auto Transformer::do_transform(Lit const &lit) const -> std::optional<Lit> {
    return transform_variant(*this, lit);
}

auto Transformer::do_transform([[maybe_unused]] LitBool const &lit) const -> std::optional<Lit> {
    return std::nullopt;
}

auto Transformer::do_transform(LitComparison const &lit) const -> std::optional<Lit> {
    return rewrite(lit, a_lhs, a_rhs);
}

auto Transformer::do_transform(LitSymbolic const &lit) const -> std::optional<Lit> {
    return rewrite(lit, a_term);
}

auto Transformer::do_transform(CondLit const &lit) const -> std::optional<CondLit> {
    return rewrite(lit, a_lit, a_cond);
}

auto Transformer::do_transform(SetAggregateElement const &elem) const -> std::optional<SetAggregateElement> {
    return rewrite(elem, a_lit, a_cond);
}

// head literal

auto Transformer::do_transform(HdLit const &lit) const -> std::optional<HdLit> {
    return transform_variant(*this, lit);
}

auto Transformer::do_transform(HdLitSimple const &lit) const -> std::optional<HdLit> {
    return transform(lit.lit());
}

auto Transformer::do_transform(HdLitDisjunctionElement const &elem) const -> std::optional<HdLitDisjunctionElement> {
    return transform_variant(*this, elem);
}

auto Transformer::do_transform(HdLitDisjunction const &lit) const -> std::optional<HdLit> {
    return rewrite(lit, a_elems);
}

auto Transformer::do_transform(HdLitSetAggregate const &lit) const -> std::optional<HdLit> {
    return rewrite(lit, a_lhs, a_elems, a_rhs);
}

auto Transformer::do_transform(HdLitAggregateElement const &elem) const -> std::optional<HdLitAggregateElement> {
    return rewrite(elem, a_tuple, a_lit, a_cond);
}

auto Transformer::do_transform(HdLitAggregate const &lit) const -> std::optional<HdLit> {
    return rewrite(lit, a_lhs, a_elems, a_rhs);
}

auto Transformer::do_transform(HdLitTheoryAtom const &lit) const -> std::optional<HdLit> {
    return rewrite(lit, a_name, a_elems, a_rhs);
}

// body literal

auto Transformer::do_transform(BdLit const &lit) const -> std::optional<BdLit> {
    return transform_variant(*this, lit);
}

auto Transformer::do_transform(BdLitSimple const &lit) const -> std::optional<BdLit> {
    return transform(lit.lit());
}

auto Transformer::do_transform(BdLitConjunction const &lit) const -> std::optional<BdLit> {
    return transform(lit.lit());
}

auto Transformer::do_transform(BdLitSetAggregate const &lit) const -> std::optional<BdLit> {
    return rewrite(lit, a_lhs, a_elems, a_rhs);
}

auto Transformer::do_transform(BdLitAggregateElement const &elem) const -> std::optional<BdLitAggregateElement> {
    return rewrite(elem, a_tuple, a_cond);
}

auto Transformer::do_transform(BdLitAggregate const &lit) const -> std::optional<BdLit> {
    return rewrite(lit, a_lhs, a_elems, a_rhs);
}

auto Transformer::do_transform(BdLitSort const &lit) const -> std::optional<BdLit> {
    return rewrite(lit, a_lhs, a_elems);
}

auto Transformer::do_transform(BdLitTheoryAtom const &lit) const -> std::optional<BdLit> {
    return rewrite(lit, a_name, a_elems, a_rhs);
}

// statement

auto Transformer::do_transform(Stm const &stm) const -> std::optional<Stm> {
    return transform_variant(*this, stm);
}

auto Transformer::do_transform(StmRule const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_head, a_body);
}

auto Transformer::do_transform(OptimizeTuple const &elem) const -> std::optional<OptimizeTuple> {
    return rewrite(elem, a_weight, a_prio, a_terms);
}

auto Transformer::do_transform(OptimizeElement const &elem) const -> std::optional<OptimizeElement> {
    return rewrite(elem, a_tuple, a_cond);
}

auto Transformer::do_transform(StmOptimize const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_elems);
}

auto Transformer::do_transform(StmWeakConstraint const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_body, a_tuple);
}

auto Transformer::do_transform(StmShow const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_term, a_body);
}

auto Transformer::do_transform(StmProject const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_atom, a_body);
}

auto Transformer::do_transform(StmExternal const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_atom, a_body, a_type);
}

auto Transformer::do_transform(Edge const &edge) const -> std::optional<Edge> {
    return rewrite(edge, a_src, a_dst);
}

auto Transformer::do_transform(StmEdge const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_edges, a_body);
}

auto Transformer::do_transform(StmHeuristic const &stm) const -> std::optional<Stm> {
    return rewrite(stm, a_atom, a_body, a_weight, a_prio, a_type);
}

auto Transformer::do_transform([[maybe_unused]] StmTheory const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmShowNothing const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmShowSig const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmProjectSig const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmDefined const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmScript const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmInclude const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmProgram const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmConst const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmParts const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

auto Transformer::do_transform([[maybe_unused]] StmComment const &stm) const -> std::optional<Stm> {
    return std::nullopt;
}

} // namespace CppClingo::Input
