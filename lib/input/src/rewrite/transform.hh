#pragma once

//! @file
//! This file contains a transformer for programs.

#include <clingo/input/program.hh>

#include <clingo/util/algorithm.hh>
#include <clingo/util/immutable_value.hh>
#include <clingo/util/optional.hh>

#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace CppClingo::Input {

//! A transformer that eases rewriting programs.
//!
//! The transformer recursively transforms expressions down to terms. A
//! transformation returns std::nullopt if an expression is unchanged.
//!
//! Classes extending the transformer override the protected do_transform()
//! methods for the expressions they want to handle. The default
//! implementations (in transform.cc) traverse the expression. Overriding
//! classes should add `using Transformer::do_transform;` to not hide the
//! remaining overloads.
//!
//! Note that the traversal is implemented via virtual functions instead of
//! CRTP to avoid instantiating it for each derived class.
class Transformer {
  public:
    Transformer() = default;
    Transformer(Transformer const &other) = default;
    Transformer(Transformer &&other) noexcept = default;
    auto operator=(Transformer const &other) -> Transformer & = default;
    auto operator=(Transformer &&other) noexcept -> Transformer & = default;
    virtual ~Transformer() = default;

    //! Transform the given expression.
    template <class U> [[nodiscard]] auto transform(U const &x) const { return do_transform(x); }

    //! Transform an optional value.
    //!
    //! Note that the transformer will never remove an optional. If this is
    //! desired, then the class extending the transformer should handle this
    //! case.
    template <class U>
    [[nodiscard]] auto transform(std::optional<U> const &opt) const -> std::optional<std::optional<U>> {
        if (opt.has_value()) {
            if (auto ret = transform(opt.value()); ret.has_value()) {
                return {std::move(ret)};
            }
        }
        return std::nullopt;
    }

    //! Transform an immutable value.
    template <class U>
    [[nodiscard]] auto transform(Util::immutable_value<U> const &ptr) const -> std::optional<Util::immutable_value<U>> {
        return Util::transform(transform(*ptr), [](U val) { return Util::make_immutable<U>(std::move(val)); });
    }

    //! Transform a pair.
    template <class U, class V>
    [[nodiscard]] auto transform(std::pair<U, V> const &pair) const -> std::optional<std::pair<U, V>> {
        auto first = transform(pair.first);
        auto second = transform(pair.second);
        if (first.has_value() || second.has_value()) {
            return std::pair<U, V>{std::move(first).value_or(pair.first), std::move(second).value_or(pair.second)};
        }
        return std::nullopt;
    }

    //! Transform a tuple.
    template <class... Args>
    [[nodiscard]] auto transform(std::tuple<Args...> const &tuple) const -> std::optional<std::tuple<Args...>> {
        return [&, this]<size_t... Indices>(std::index_sequence<Indices...>) -> std::optional<std::tuple<Args...>> {
            auto res = std::tuple{this->transform(std::get<Indices>(tuple))...};
            if ((std::get<Indices>(res).has_value() || ...)) {
                return std::tuple<Args...>{std::move(std::get<Indices>(res)).value_or(std::get<Indices>(tuple))...};
            }
            return std::nullopt;
        }(std::index_sequence_for<Args...>());
    }

    //! Transform an array.
    template <class U>
    [[nodiscard]] auto transform(Util::immutable_array<U> const &vec) const -> std::optional<Util::immutable_array<U>> {
        size_t n = 0;
        std::optional<std::vector<std::remove_const_t<U>>> ret;
        for (auto const &elem : vec) {
            auto transformed = transform(elem);
            if (transformed && !ret.has_value()) {
                ret = Util::copy_prefix(vec, n);
            }
            if (ret.has_value()) {
                ret->emplace_back(std::move(transformed).value_or(elem));
            }
            ++n;
        }
        return ret;
    }

    //! Transform the given attributes of a record.
    template <class U, class... Attr> auto rewrite(U const &expr, Attr... attrs) const -> std::optional<U> {
        return [&]<size_t... Indices>([[maybe_unused]] std::index_sequence<Indices...> seq) {
            auto args =
                std::make_tuple(std::optional<std::decay_t<decltype(expr.template get_value<Attr::tag>())>>{}...);
            ((std::get<Indices>(args) = transform(expr.template get_value<Attr::tag>())), ...);
            return expr.rewrite((attrs = std::move(get<Indices>(args)))...);
        }(std::index_sequence_for<Attr...>());
    }

  protected:
    //! Catch transformations of unsupported types.
    //!
    //! This also prevents implicit conversions to one of the variant types.
    template <class U> void do_transform(U const &x) const = delete;

    // ignored

    [[nodiscard]] static auto do_transform([[maybe_unused]] String const &x) -> std::optional<String> {
        return std::nullopt;
    }
    [[nodiscard]] static auto do_transform([[maybe_unused]] SharedString const &x) -> std::optional<SharedString> {
        return std::nullopt;
    }
    [[nodiscard]] static auto do_transform([[maybe_unused]] Relation const &x) -> std::optional<Relation> {
        return std::nullopt;
    }

    // term

    [[nodiscard]] virtual auto do_transform(Projection const &term) const -> std::optional<Projection>;
    [[nodiscard]] virtual auto do_transform(Argument const &arg) const -> std::optional<Argument>;
    [[nodiscard]] virtual auto do_transform(ArgumentTuple const &tuple) const -> std::optional<ArgumentTuple>;
    [[nodiscard]] virtual auto do_transform(TupleElement const &elem) const -> std::optional<TupleElement>;
    [[nodiscard]] virtual auto do_transform(FormatFieldExpression const &field) const
        -> std::optional<FormatFieldExpression>;
    [[nodiscard]] virtual auto do_transform(FormatFieldLiteral const &field) const -> std::optional<FormatFieldLiteral>;
    [[nodiscard]] virtual auto do_transform(FormatField const &field) const -> std::optional<FormatField>;
    [[nodiscard]] virtual auto do_transform(Term const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermSymbol const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermVariable const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermFunction const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermTuple const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermAbs const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermFormatString const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermUnary const &term) const -> std::optional<Term>;
    [[nodiscard]] virtual auto do_transform(TermBinary const &term) const -> std::optional<Term>;

    // theory

    [[nodiscard]] virtual auto do_transform(UnparsedElement const &elem) const -> std::optional<UnparsedElement>;
    [[nodiscard]] virtual auto do_transform(TheoryTerm const &term) const -> std::optional<TheoryTerm>;
    [[nodiscard]] virtual auto do_transform(TheoryTermUnparsed const &term) const -> std::optional<TheoryTerm>;
    [[nodiscard]] virtual auto do_transform(TheoryTermSymbol const &term) const -> std::optional<TheoryTerm>;
    [[nodiscard]] virtual auto do_transform(TheoryTermVariable const &term) const -> std::optional<TheoryTerm>;
    [[nodiscard]] virtual auto do_transform(TheoryTermTuple const &term) const -> std::optional<TheoryTerm>;
    [[nodiscard]] virtual auto do_transform(TheoryTermFunction const &term) const -> std::optional<TheoryTerm>;
    [[nodiscard]] virtual auto do_transform(TheoryRGuard const &guard) const -> std::optional<TheoryRGuard>;
    [[nodiscard]] virtual auto do_transform(TheoryElement const &elem) const -> std::optional<TheoryElement>;

    // literal

    [[nodiscard]] virtual auto do_transform(Lit const &lit) const -> std::optional<Lit>;
    [[nodiscard]] virtual auto do_transform(LitBool const &lit) const -> std::optional<Lit>;
    [[nodiscard]] virtual auto do_transform(LitComparison const &lit) const -> std::optional<Lit>;
    [[nodiscard]] virtual auto do_transform(LitSymbolic const &lit) const -> std::optional<Lit>;
    [[nodiscard]] virtual auto do_transform(CondLit const &lit) const -> std::optional<CondLit>;
    [[nodiscard]] virtual auto do_transform(SetAggregateElement const &elem) const
        -> std::optional<SetAggregateElement>;

    // head literal

    [[nodiscard]] virtual auto do_transform(HdLit const &lit) const -> std::optional<HdLit>;
    [[nodiscard]] virtual auto do_transform(HdLitSimple const &lit) const -> std::optional<HdLit>;
    [[nodiscard]] virtual auto do_transform(HdLitDisjunctionElement const &elem) const
        -> std::optional<HdLitDisjunctionElement>;
    [[nodiscard]] virtual auto do_transform(HdLitDisjunction const &lit) const -> std::optional<HdLit>;
    [[nodiscard]] virtual auto do_transform(HdLitSetAggregate const &lit) const -> std::optional<HdLit>;
    [[nodiscard]] virtual auto do_transform(HdLitAggregateElement const &elem) const
        -> std::optional<HdLitAggregateElement>;
    [[nodiscard]] virtual auto do_transform(HdLitAggregate const &lit) const -> std::optional<HdLit>;
    [[nodiscard]] virtual auto do_transform(HdLitTheoryAtom const &lit) const -> std::optional<HdLit>;

    // body literal

    [[nodiscard]] virtual auto do_transform(BdLit const &lit) const -> std::optional<BdLit>;
    [[nodiscard]] virtual auto do_transform(BdLitSimple const &lit) const -> std::optional<BdLit>;
    [[nodiscard]] virtual auto do_transform(BdLitConjunction const &lit) const -> std::optional<BdLit>;
    [[nodiscard]] virtual auto do_transform(BdLitSetAggregate const &lit) const -> std::optional<BdLit>;
    [[nodiscard]] virtual auto do_transform(BdLitAggregateElement const &elem) const
        -> std::optional<BdLitAggregateElement>;
    [[nodiscard]] virtual auto do_transform(BdLitAggregate const &lit) const -> std::optional<BdLit>;
    [[nodiscard]] virtual auto do_transform(BdLitSort const &lit) const -> std::optional<BdLit>;
    [[nodiscard]] virtual auto do_transform(BdLitTheoryAtom const &lit) const -> std::optional<BdLit>;

    // statement

    [[nodiscard]] virtual auto do_transform(Stm const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmRule const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(OptimizeTuple const &elem) const -> std::optional<OptimizeTuple>;
    [[nodiscard]] virtual auto do_transform(OptimizeElement const &elem) const -> std::optional<OptimizeElement>;
    [[nodiscard]] virtual auto do_transform(StmOptimize const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmWeakConstraint const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmShow const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmProject const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmExternal const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(Edge const &edge) const -> std::optional<Edge>;
    [[nodiscard]] virtual auto do_transform(StmEdge const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmHeuristic const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmTheory const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmShowNothing const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmShowSig const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmProjectSig const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmDefined const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmScript const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmInclude const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmProgram const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmConst const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmParts const &stm) const -> std::optional<Stm>;
    [[nodiscard]] virtual auto do_transform(StmComment const &stm) const -> std::optional<Stm>;
};

} // namespace CppClingo::Input
