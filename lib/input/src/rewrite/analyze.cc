#include <clingo/input/print.hh>

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/evaluate.hh>
#include <clingo/input/rewrite/visit_variables.hh>

#include <clingo/util/print.hh>
#include <clingo/util/type_traits.hh>

#include <algorithm>

#include "visit.hh"

namespace CppClingo::Input {

namespace {

struct AlwaysNumeric {
    auto operator()(Term const &term) const -> bool { return std::visit(*this, term); }

    auto operator()(TermSymbol const &term) const -> bool { return term.value().type() == SymbolType::number; }

    auto operator()(TermTuple const &term) const -> bool {
        // NOTE: only a parenthesized term can evaluate to a number
        auto const *elem = term.pool().size() == 1 ? std::get_if<Term>(&term.pool().front()) : nullptr;
        return elem != nullptr && (*this)(*elem);
    }

    auto operator()(TermUnary const &term) const -> bool {
        return term.op() == UnaryOperator::negate || std::visit(*this, *term.rhs());
    }

    template <class T> auto operator()([[maybe_unused]] T const &term) const -> bool {
        if constexpr (Util::is_among<T, TermAbs, TermBinary>) {
            return true;
        } else {
            static_assert(Util::is_among<T, TermVariable, TermFunction, TermFormatString>);
            return false;
        }
    }
};

struct NeverNumeric {
    auto operator()(Term const &term) const -> bool { return std::visit(*this, term); }

    auto operator()(TermSymbol const &term) const -> bool { return term.value().type() != SymbolType::number; }

    auto operator()(TermTuple const &term) const -> bool {
        // NOTE: a parenthesized term is not a tuple
        return term.pool().size() == 1 && std::visit(
                                              [this]<class T>(T const &elem) {
                                                  if constexpr (std::is_same_v<T, Term>) {
                                                      return (*this)(elem);
                                                  } else {
                                                      return true;
                                                  }
                                              },
                                              term.pool().front());
    }

    auto operator()(TermFunction const &term) const -> bool { return !term.external(); }

    auto operator()(TermUnary const &term) const -> bool {
        return term.op() == UnaryOperator::minus && std::visit(*this, *term.rhs());
    }

    template <class T> auto operator()([[maybe_unused]] T const &term) const -> bool {
        if constexpr (Util::is_among<T, TermAbs, TermBinary, TermVariable>) {
            return false;
        } else {
            static_assert(Util::is_among<T, TermFormatString>);
            return true;
        }
    }
};

struct IsMatchable {
    auto operator()(TermFunction const &term) const -> bool {
        return !term.external() && std::ranges::all_of(term.pool(), *this);
    }

    auto operator()(TermTuple const &term) const -> bool { return std::ranges::all_of(term.pool(), *this); }

    auto operator()(ArgumentTuple const &tuple) const -> bool { return std::ranges::all_of(tuple.elems(), *this); }

    auto operator()(TermUnary const &term) const -> bool {
        return term.op() == UnaryOperator::minus && std::visit(*this, *term.rhs());
    }

    auto operator()(TermBinary const &term) const -> bool { return is_linear(term); }

    template <class T> auto operator()(T const &term) const -> bool {
        if constexpr (Util::is_among<T, Term, Argument, TupleElement>) {
            return std::visit(*this, term);
        } else if constexpr (Util::is_among<T, TermAbs, TermFormatString>) {
            return false;
        } else if constexpr (Util::is_among<T, TermSymbol, Projection, TermVariable>) {
            return true;
        } else {
            static_assert(Util::is_among<T, void>);
            return false;
        }
    }
};

struct IsTest {
    template <class T> auto operator()([[maybe_unused]] T const &lit) const -> bool {
        if constexpr (Util::is_among<T, Lit, BdLit>) {
            return std::visit(*this, lit);
        } else if constexpr (Util::is_among<T, BdLitSimple>) {
            return (*this)(lit.lit());
        } else if constexpr (Util::is_among<T, LitBool, LitComparison>) {
            return true;
        } else {
            static_assert(Util::is_among<T, BdLitConjunction, BdLitSetAggregate, BdLitAggregate, BdLitSort,
                                         BdLitTheoryAtom, LitSymbolic>);
            return false;
        }
    }
};

struct IsAtom {
    template <class T> auto operator()([[maybe_unused]] T const &lit) const -> bool {
        if constexpr (Util::is_among<T, LitBool, LitComparison, HdLitSetAggregate, BdLitSetAggregate, HdLitAggregate,
                                     HdLitTheoryAtom, BdLitConjunction, BdLitAggregate, BdLitSort, BdLitTheoryAtom>) {
            return false;
        } else if constexpr (Util::is_among<T, HdLitSimple, BdLitSimple>) {
            return (*this)(lit.lit());
        } else {
            static_assert(Util::is_among<T, Lit, HdLit, BdLit>);
            return std::visit(*this, lit);
        }
    }

    auto operator()(LitSymbolic const &lit) const -> bool { return lit.sign() == Sign::none; }

    auto operator()(HdLitDisjunction const &lit) const -> bool {
        if (lit.elems().size() != 1) {
            return false;
        }
        auto const *front = std::get_if<Lit>(&lit.elems().front());
        return front != nullptr && (*this)(*front);
    }
};

struct DerivesAtoms {
    auto operator()(HdLit const &lit) const -> bool { return std::visit(*this, lit); }

    auto operator()(HdLitSimple const &lit) const -> bool { return is_atom(lit.lit()); }

    auto operator()(HdLitDisjunction const &lit) const -> bool {
        return std::ranges::any_of(lit.elems(), [](auto const &elem) {
            auto const *clit = std::get_if<CondLit>(&elem);
            return is_atom(clit != nullptr ? clit->lit() : std::get<Lit>(elem));
        });
    }

    auto operator()(HdLitAggregate const &lit) const -> bool {
        return std::ranges::any_of(lit.elems(), [](auto const &elem) { return is_atom(elem.lit()); });
    }

    auto operator()(HdLitSetAggregate const &lit) const -> bool {
        return std::ranges::any_of(lit.elems(), [](auto const &elem) { return is_atom(elem.lit()); });
    }

    // NOTE: there are no cycles through theory atoms
    auto operator()([[maybe_unused]] HdLitTheoryAtom const &lit) const -> bool { return false; }
};

//! The IsFact checks if a given term can be represented as a symbol.
//!
//! It recursively visits terms, attempting to construct a `Symbol`. If
//! successful, it returns the corresponding `Symbol`; otherwise, it returns
//! `std::nullopt`.
class IsFact {
  public:
    explicit IsFact(SymbolStore &store) : store_{&store} {}

    template <class T> auto operator()(T const &x) const -> bool = delete;

    auto operator()(Term const &term) const -> std::optional<Symbol> { return std::visit(*this, term); }

    auto operator()([[maybe_unused]] TermVariable const &term) const -> std::optional<Symbol> { return std::nullopt; }

    auto operator()(TermSymbol const &term) const -> std::optional<Symbol> { return term.value(); }

    auto operator()(TermFormatString const &term) const -> std::optional<Symbol> {
        // NOTE: identifiers might be constants or program parameters, which
        // are substituted later and cannot be replaced in the formatted string
        return evaluate_format(*store_, term, [this](Term const &field) -> std::optional<Symbol> {
            if (auto res = (*this)(field); res && !has_identifier(*res)) {
                return res;
            }
            return std::nullopt;
        });
    }

    auto operator()(ArgumentTuple const &tuple) const -> std::optional<SymbolVec> {
        SymbolVec res;
        res.reserve(tuple.elems().size());
        for (auto const &x : tuple.elems()) {
            auto const *term = std::get_if<Term>(&x);
            if (term == nullptr) {
                return std::nullopt;
            }
            auto res_term = (*this)(*term);
            if (!res_term) {
                return std::nullopt;
            }
            res.emplace_back(*res_term);
        }
        return res;
    }

    auto operator()(TermFunction const &term) const -> std::optional<Symbol> {
        if (term.pool().size() != 1 || term.external()) {
            return std::nullopt;
        }
        if (auto res_args = (*this)(term.pool().front()); res_args) {
            return store_->fun_ref(term.name(), res_args.value(), false);
        }
        return std::nullopt;
    }

    auto operator()(TermTuple const &term) const -> std::optional<Symbol> {
        if (term.pool().size() != 1) {
            return std::nullopt;
        }
        return std::visit(
            [this]<class T>(T const &x) -> std::optional<Symbol> {
                if constexpr (std::is_same_v<T, Term>) {
                    return (*this)(x);
                }
                if constexpr (std::is_same_v<T, ArgumentTuple>) {
                    if (auto tuple = (*this)(x); tuple) {
                        return store_->tup_ref(*tuple);
                    }
                    return std::nullopt;
                }
            },
            term.pool().front());
    }

    auto operator()(TermAbs const &term) const -> std::optional<Symbol> {
        if (term.pool().size() != 1) {
            return std::nullopt;
        }
        if (auto arg = (*this)(term.pool().front()); arg && arg->type() == SymbolType::number) {
            return store_->num_ref(abs(arg->num()));
        }
        return std::nullopt;
    }

    auto operator()(TermUnary const &term) const -> std::optional<Symbol> {
        if (auto rhs = (*this)(*term.rhs()); rhs) {
            return evaluate(*store_, term.op(), rhs.value());
        }
        return std::nullopt;
    }

    auto operator()(TermBinary const &term) const -> std::optional<Symbol> {
        if (term.op() == BinaryOperator::dots) {
            return std::nullopt;
        }
        // NOTE: huge powers are left to the rewriting, which informs about them
        if (auto lhs = (*this)(*term.lhs()), rhs = (*this)(*term.rhs());
            lhs && rhs && !is_huge_pow(*lhs, term.op(), *rhs)) {
            return evaluate(*store_, *lhs, term.op(), *rhs);
        }
        return std::nullopt;
    }

  private:
    //! Check if the symbol contains a function symbol without arguments.
    static auto has_identifier(Symbol sym) -> bool {
        if (sym.type() == SymbolType::tuple || sym.type() == SymbolType::function) {
            auto args = sym.args();
            return (sym.type() == SymbolType::function && args.empty()) ||
                   std::ranges::any_of(args, [](Symbol arg) { return has_identifier(arg); });
        }
        return false;
    }

    SymbolStore *store_;
};

struct GetSignature {
    auto operator()(TermFunction const &term) -> std::optional<std::tuple<String, size_t, bool>> {
        if (!term.external() && term.pool().size() == 1) {
            return std::tuple{term.name(), term.pool().front().elems().size(), false};
        }
        return std::nullopt;
    }
    auto operator()(TermUnary const &term) -> std::optional<std::tuple<String, size_t, bool>> {
        if (term.op() == UnaryOperator::minus) {
            return Util::transform(std::visit(*this, *term.rhs()), [](auto sig) {
                return std::tuple{std::get<0>(sig), std::get<1>(sig), !std::get<2>(sig)};
            });
        }
        return std::nullopt;
    }
    auto operator()(TermSymbol const &term) -> std::optional<std::tuple<String, size_t, bool>> {
        auto val = term.value();
        if (val.type() == SymbolType::function) {
            return std::tuple{val.name(), val.args().size(), val.has_sign()};
        }
        return std::nullopt;
    }
    auto operator()([[maybe_unused]] auto const &term) -> std::optional<std::tuple<String, size_t, bool>> {
        return std::nullopt;
    }
};

struct HasUniqueValue {
    auto operator()(TermFunction const &term) const -> bool {
        return !term.external() && term.pool().size() == 1 && (*this)(term.pool().front());
    }

    auto operator()(TermTuple const &term) const -> bool {
        return term.pool().size() == 1 && (*this)(term.pool().front());
    }

    auto operator()(ArgumentTuple const &tuple) const -> bool { return std::ranges::all_of(tuple.elems(), *this); }

    auto operator()(TermUnary const &term) const -> bool {
        // NOTE: classical negation of a function or number is defined
        if (term.op() != UnaryOperator::minus) {
            return false;
        }
        if (auto const *sym = std::get_if<TermSymbol>(&*term.rhs()); sym != nullptr) {
            auto type = sym->value().type();
            return type == SymbolType::number || type == SymbolType::function;
        }
        auto const *fun = std::get_if<TermFunction>(&*term.rhs());
        return fun != nullptr && (*this)(*fun);
    }

    template <class T> auto operator()(T const &term) const -> bool {
        if constexpr (Util::is_among<T, Term, Argument, TupleElement>) {
            return std::visit(*this, term);
        } else if constexpr (Util::is_among<T, TermSymbol, TermVariable>) {
            return true;
        } else {
            static_assert(Util::is_among<T, Projection, TermAbs, TermBinary, TermFormatString>);
            return false;
        }
    }
};

class ExtractCanFail final : public Visitor {
  public:
    explicit ExtractCanFail(std::vector<Term> &result) : result{&result} {}

  private:
    using Visitor::do_visit;

    void do_visit(TermFunction const &term) const override {
        if (term.external()) {
            result->emplace_back(term);
        } else {
            visit(term.pool());
        }
    }

    void do_visit(TermAbs const &term) const override { result->emplace_back(term); }

    void do_visit(TermUnary const &term) const override {
        // NOTE: classical negation of a symbolic function cannot fail
        auto const *fun = std::get_if<TermFunction>(&*term.rhs());
        if (is_symbol(*term.rhs()) || (term.op() == UnaryOperator::minus && fun != nullptr && !fun->external())) {
            visit(*term.rhs());
        } else {
            result->emplace_back(term);
        }
    }

    void do_visit(TermBinary const &term) const override { result->emplace_back(term); }

    std::vector<Term> *result;
};

} // namespace

auto is_identifier(TermFunction const &term) -> bool {
    return !term.external() && term.pool().size() == 1 && term.pool().front().elems().empty();
}

auto is_identifier(Term const &term) -> bool {
    if (auto const *fun = std::get_if<TermFunction>(&term); fun != nullptr) {
        return is_identifier(*fun);
    }
    auto const *sym = std::get_if<TermSymbol>(&term);
    return sym != nullptr && sym->value().type() == SymbolType::function && sym->value().args().empty() &&
           !sym->value().has_sign();
}

auto is_signed_identifier(Term const &term) -> bool {
    if (auto const *un = std::get_if<TermUnary>(&term); un != nullptr) {
        return un->op() == UnaryOperator::minus && is_identifier(*un->rhs());
    }
    if (auto const *sym = std::get_if<TermSymbol>(&term); sym != nullptr) {
        return sym->value().type() == SymbolType::function && sym->value().args().empty();
    }
    return is_identifier(term);
}

namespace {

//! Strip parentheses around a single term, which are not printed.
auto strip_parens(Term const &term) -> Term const & {
    auto const *res = &term;
    for (auto const *tup = std::get_if<TermTuple>(res);
         tup != nullptr && tup->pool().size() == 1 && std::holds_alternative<Term>(tup->pool().front());
         tup = std::get_if<TermTuple>(res)) {
        res = &std::get<Term>(tup->pool().front());
    }
    return *res;
}

} // namespace

auto is_signature(Term const &term) -> bool {
    auto const *bin = std::get_if<TermBinary>(&strip_parens(term));
    if (bin == nullptr || bin->op() != BinaryOperator::div) {
        return false;
    }
    auto const &lhs = strip_parens(*bin->lhs());
    auto const *un = std::get_if<TermUnary>(&lhs);
    if (un != nullptr ? un->op() != UnaryOperator::minus || !is_identifier(strip_parens(*un->rhs()))
                      : !is_signed_identifier(lhs)) {
        return false;
    }
    auto const *arity = std::get_if<TermSymbol>(&strip_parens(*bin->rhs()));
    return arity != nullptr && arity->value().type() == SymbolType::number && arity->value().num() >= 0;
}

[[nodiscard]] auto is_linear(TermBinary const &term) -> bool {
    if (term.op() != BinaryOperator::plus) {
        return false;
    }
    auto const *mul = std::get_if<TermBinary>(&term.lhs().get());
    if (mul == nullptr || mul->op() != BinaryOperator::times) {
        return false;
    }
    auto const *n = std::get_if<TermSymbol>(&term.rhs().get());
    if (n == nullptr || n->value().type() != SymbolType::number) {
        return false;
    }
    auto const *m = std::get_if<TermSymbol>(&mul->lhs().get());
    if (m == nullptr || m->value().type() != SymbolType::number || m->value().num() == 0) {
        return false;
    }
    return std::get_if<TermVariable>(&mul->rhs().get()) != nullptr;
}

[[nodiscard]] auto is_linear(Term const &term) -> bool {
    auto const *bin = std::get_if<TermBinary>(&term);
    return bin != nullptr && is_linear(*bin);
}

//! Check if the given term is a linear term and return an object to access its elements.
auto check_linear(TermBinary const &term) -> std::optional<LinearTerm> {
    if (is_linear(term)) {
        return LinearTerm{term};
    }
    return std::nullopt;
}

//! Check if the given term is a linear term and return an object to access its elements.
auto check_linear(Term const &term) -> std::optional<LinearTerm> {
    if (auto const *bin = std::get_if<TermBinary>(&term); bin != nullptr) {
        return check_linear(*bin);
    }
    return std::nullopt;
}

[[nodiscard]] auto is_interval(Term const &term) -> bool {
    auto const *bin = std::get_if<TermBinary>(&term);
    return bin != nullptr && is_interval(*bin);
}

[[nodiscard]] auto is_external(Term const &term) -> bool {
    auto const *fun = std::get_if<TermFunction>(&term);
    return fun != nullptr && fun->external();
}

[[nodiscard]] auto is_interval(TermBinary const &term) -> bool {
    return term.op() == BinaryOperator::dots;
}

[[nodiscard]] auto always_numeric(Term const &term) -> bool {
    return AlwaysNumeric{}(term);
}

[[nodiscard]] auto never_numeric(Term const &term) -> bool {
    return NeverNumeric{}(term);
}

namespace {

//! Check if the term is an atom without classical negation.
auto is_pos_atom(Term const &term) -> bool {
    if (auto const *fun = std::get_if<TermFunction>(&term); fun != nullptr) {
        return !fun->external();
    }
    auto const *sym = std::get_if<TermSymbol>(&term);
    return sym != nullptr && sym->value().type() == SymbolType::function;
}

} // namespace

auto is_atom(TermUnary const &term) -> bool {
    return term.op() == UnaryOperator::minus && is_pos_atom(*term.rhs());
}

auto is_atom(Term const &term) -> bool {
    if (auto const *un = std::get_if<TermUnary>(&term); un != nullptr) {
        return is_atom(*un);
    }
    return is_pos_atom(term);
}

auto is_atom(Lit const &lit) -> bool {
    return IsAtom{}(lit);
}

auto is_atom(HdLit const &lit) -> bool {
    return IsAtom{}(lit);
}

auto is_atom(BdLit const &lit) -> bool {
    return IsAtom{}(lit);
}

auto is_test(BdLit const &lit) -> bool {
    return IsTest{}(lit);
}

auto derives_atoms(HdLit const &lit) -> bool {
    return DerivesAtoms{}(lit);
}

auto is_fact(SymbolStore &store, StmRule const &rule) -> std::optional<Symbol> {
    if (auto const *head = std::get_if<HdLitSimple>(&rule.head()); head != nullptr && rule.body().empty()) {
        if (auto const *lit = std::get_if<LitSymbolic>(&head->lit()); lit != nullptr && lit->sign() == Sign::none) {
            return IsFact{store}(lit->term());
        }
    }
    return std::nullopt;
}

auto is_fact(SymbolStore &store, Stm const &stm) -> std::optional<Symbol> {
    if (auto const *rule = std::get_if<StmRule>(&stm); rule != nullptr) {
        return is_fact(store, *rule);
    }
    return std::nullopt;
}

auto ground_atom(SymbolStore &store, Term const &term) -> std::optional<Symbol> {
    if (auto atom = IsFact{store}(term); atom && atom->type() == SymbolType::function) {
        return atom;
    }
    return std::nullopt;
}

auto check_global(Logger &log, VariableSet const &global, Stm const &stm) -> bool {
    VariableSet new_global = select_variables(stm, VariableContext::global, global.size());
    std::vector<String> unsafe;
    visit_variables(
        stm,
        [&]([[maybe_unused]] Location const &loc, String var) {
            if (!var.starts_with("$") && global.contains(var) != new_global.contains(var)) {
                unsafe.emplace_back(var);
            }
        },
        VariableContext::all);
    if (!unsafe.empty()) {
        std::ranges::sort(unsafe);
        unsafe.erase(std::ranges::unique(unsafe).begin(), unsafe.end());
        CLINGO_REPORT_LOC(log, error, location(stm)) << "unsafe variables in:\n"
                                                     << "  " << stm << "\n"
                                                     << "note: the following variables are unsafe:\n"
                                                     << "  " << Util::p_range(unsafe, ", ");
        return false;
    }
    return true;
}

auto is_matchable(Term const &term) -> bool {
    return std::visit(IsMatchable{}, term);
}

auto has_unique_value(Term const &term) -> bool {
    return HasUniqueValue{}(term);
}

auto signature(Term const &term) -> std::optional<std::tuple<String, size_t, bool>> {
    return std::visit(GetSignature{}, term);
}

void extract_can_fail(Term const &term, std::vector<Term> &result) {
    ExtractCanFail{result}.visit(term);
}

} // namespace CppClingo::Input
