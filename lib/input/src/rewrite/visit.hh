#pragma once

//! @file
//! This file contains utilities for visiting generic data structures.

#include <clingo/input/program.hh>

#include <clingo/util/immutable_value.hh>

#include <optional>
#include <tuple>
#include <utility>

namespace CppClingo::Input {

//! A visitor that eases visiting programs (and standard types).
//!
//! The visitor visits expressions down to terms but does not visit more
//! specific types like theory definitions, etc. Check the implementation in
//! visit.cc.
//!
//! Classes extending the visitor override the protected do_visit() methods for
//! the expressions they want to handle. Overriding classes should add `using
//! Visitor::do_visit;` to not hide the remaining overloads.
//!
//! Note that the traversal is implemented via virtual functions instead of
//! CRTP to avoid instantiating it for each derived class.
class Visitor {
  public:
    Visitor() = default;
    Visitor(Visitor const &other) = default;
    Visitor(Visitor &&other) noexcept = default;
    auto operator=(Visitor const &other) -> Visitor & = default;
    auto operator=(Visitor &&other) noexcept -> Visitor & = default;
    virtual ~Visitor() = default;

    //! Recursively visit the given expression.
    template <class U> void visit(U const &x) const { do_visit(x); }

    //! Recursively visit all of the given arguments.
    template <class... U> void visit(U const &...args) const { (visit(args), ...); }

    //! Visit an optional value.
    template <class U> void visit(std::optional<U> const &opt) const {
        if (opt.has_value()) {
            visit(opt.value());
        }
    }

    //! Visit an immutable value.
    template <class U> void visit(Util::immutable_value<U> const &ptr) const { visit(*ptr); }

    //! Visit a pair.
    template <class U, class V> void visit(std::pair<U, V> const &pair) const {
        visit(pair.first);
        visit(pair.second);
    }

    //! Visit a tuple.
    template <class... U> void visit(std::tuple<U...> const &tup) const {
        [&, this]<size_t... I>([[maybe_unused]] std::index_sequence<I...> indices) {
            (this->visit(std::get<I>(tup)), ...);
        }(std::index_sequence_for<U...>{});
    }

    //! Visit an array.
    template <class U> void visit(Util::immutable_array<U> const &vec) const {
        for (auto const &elem : vec) {
            visit(elem);
        }
    }

    //! Visit the given expression.
    void operator()(auto const &x) const { visit(x); }

  protected:
    //! Catch visits of unsupported types.
    //!
    //! This also prevents implicit conversions to one of the variant types.
    template <class U> void do_visit(U const &x) const = delete;

    // ignored

    static void do_visit([[maybe_unused]] String const &x) {}
    static void do_visit([[maybe_unused]] SharedString const &x) {}
    static void do_visit([[maybe_unused]] Relation const &x) {}

    // term

    virtual void do_visit(Projection const &term) const;
    virtual void do_visit(Argument const &arg) const;
    virtual void do_visit(ArgumentTuple const &tuple) const;
    virtual void do_visit(TupleElement const &elem) const;
    virtual void do_visit(FormatFieldExpression const &field) const;
    virtual void do_visit(FormatFieldLiteral const &field) const;
    virtual void do_visit(FormatField const &field) const;
    virtual void do_visit(Term const &term) const;
    virtual void do_visit(TermSymbol const &term) const;
    virtual void do_visit(TermVariable const &term) const;
    virtual void do_visit(TermFunction const &term) const;
    virtual void do_visit(TermTuple const &term) const;
    virtual void do_visit(TermAbs const &term) const;
    virtual void do_visit(TermFormatString const &term) const;
    virtual void do_visit(TermUnary const &term) const;
    virtual void do_visit(TermBinary const &term) const;

    // theory

    virtual void do_visit(UnparsedElement const &elem) const;
    virtual void do_visit(TheoryTerm const &term) const;
    virtual void do_visit(TheoryTermUnparsed const &term) const;
    virtual void do_visit(TheoryTermSymbol const &term) const;
    virtual void do_visit(TheoryTermVariable const &term) const;
    virtual void do_visit(TheoryTermTuple const &term) const;
    virtual void do_visit(TheoryTermFunction const &term) const;
    virtual void do_visit(TheoryRGuard const &guard) const;
    virtual void do_visit(TheoryElement const &elem) const;

    // literal

    virtual void do_visit(Lit const &lit) const;
    virtual void do_visit(LitBool const &lit) const;
    virtual void do_visit(LitComparison const &lit) const;
    virtual void do_visit(LitSymbolic const &lit) const;
    virtual void do_visit(CondLit const &lit) const;
    virtual void do_visit(SetAggregateElement const &elem) const;

    // head literal

    virtual void do_visit(HdLit const &lit) const;
    virtual void do_visit(HdLitSimple const &lit) const;
    virtual void do_visit(HdLitDisjunctionElement const &elem) const;
    virtual void do_visit(HdLitDisjunction const &lit) const;
    virtual void do_visit(HdLitSetAggregate const &lit) const;
    virtual void do_visit(HdLitAggregateElement const &elem) const;
    virtual void do_visit(HdLitAggregate const &lit) const;
    virtual void do_visit(HdLitTheoryAtom const &lit) const;

    // body literal

    virtual void do_visit(BdLit const &lit) const;
    virtual void do_visit(BdLitSimple const &lit) const;
    virtual void do_visit(BdLitConjunction const &lit) const;
    virtual void do_visit(BdLitSetAggregate const &lit) const;
    virtual void do_visit(BdLitAggregateElement const &elem) const;
    virtual void do_visit(BdLitAggregate const &lit) const;
    virtual void do_visit(BdLitSort const &lit) const;
    virtual void do_visit(BdLitTheoryAtom const &lit) const;

    // statement

    virtual void do_visit(Stm const &stm) const;
    virtual void do_visit(StmRule const &stm) const;
    virtual void do_visit(OptimizeTuple const &tuple) const;
    virtual void do_visit(OptimizeElement const &elem) const;
    virtual void do_visit(StmOptimize const &stm) const;
    virtual void do_visit(StmWeakConstraint const &stm) const;
    virtual void do_visit(StmShow const &stm) const;
    virtual void do_visit(StmProject const &stm) const;
    virtual void do_visit(StmExternal const &stm) const;
    virtual void do_visit(Edge const &edge) const;
    virtual void do_visit(StmEdge const &stm) const;
    virtual void do_visit(StmHeuristic const &stm) const;
    virtual void do_visit(StmTheory const &stm) const;
    virtual void do_visit(StmShowNothing const &stm) const;
    virtual void do_visit(StmShowSig const &stm) const;
    virtual void do_visit(StmProjectSig const &stm) const;
    virtual void do_visit(StmDefined const &stm) const;
    virtual void do_visit(StmScript const &stm) const;
    virtual void do_visit(StmInclude const &stm) const;
    virtual void do_visit(StmProgram const &stm) const;
    virtual void do_visit(StmConst const &stm) const;
    virtual void do_visit(StmParts const &stm) const;
    virtual void do_visit(StmComment const &stm) const;
};

} // namespace CppClingo::Input
