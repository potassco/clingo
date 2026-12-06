#include "transform.hh"
#include "visit.hh"

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/evaluate.hh>
#include <clingo/input/rewrite/simplify.hh>
#include <clingo/input/rewrite/substitute.hh>
#include <clingo/input/rewrite/visit_variables.hh>

#include <clingo/util/result.hh>

namespace CppClingo::Input {

namespace {

class MapParams final : public Transformer {
  public:
    explicit MapParams(RewriteContext &ctx) : ctx_{&ctx} {}

    // term

    [[nodiscard]] auto var(size_t param) const { return ctx_->store().string_ref("$" + std::to_string(param)); }

    //! Transform a symbol span into a term tuple/theory term array.
    template <bool plain_term>
    [[nodiscard]] auto map_args(Location const &loc, SymbolSpan args) const
        -> std::optional<std::variant<SymbolVec, std::conditional_t<plain_term, ArgumentTuple, TheoryTermArray>>> {
        using TermArrayValueType = std::conditional_t<plain_term, Argument, TheoryTerm>;
        using TermSymbolType = std::conditional_t<plain_term, TermSymbol, TheoryTermSymbol>;
        using TermType = std::conditional_t<plain_term, Term, TheoryTerm>;
        using TermArrayType = std::conditional_t<plain_term, ArgumentTuple, TheoryTermArray>;

        std::optional<std::vector<std::variant<TermType, Symbol>>> res_args;
        bool constant = true;
        {
            std::ptrdiff_t i = 0;
            for (auto arg : args) {
                auto res_arg = map_symbol<plain_term>(loc, arg);
                if (res_arg.has_value() || res_args.has_value()) {
                    if (!res_args.has_value()) {
                        res_args.emplace();
                        res_args->reserve(args.size());
                        res_args->insert(res_args->end(), args.begin(), args.begin() + i);
                    }
                    res_args->emplace_back(std::move(res_arg).value_or(arg));
                    if (constant && std::holds_alternative<TermType>(res_args->back())) {
                        constant = false;
                    }
                }
                ++i;
            }
        }
        if (!res_args) {
            return std::nullopt;
        }
        if (constant) {
            auto tuple = SymbolVec{};
            tuple.reserve(res_args->size());
            for (auto &&arg : *res_args) {
                tuple.emplace_back(std::get<Symbol>(arg));
            }
            return tuple;
        }
        auto tuple = std::vector<TermArrayValueType>{};
        tuple.reserve(res_args->size());
        for (auto &&arg : *res_args) {
            tuple.emplace_back(std::visit(
                [&loc]<class T>(T x) -> TermType {
                    if constexpr (std::is_same_v<T, Symbol>) {
                        return TermSymbolType{loc, x};
                    }
                    if constexpr (std::is_same_v<T, TermType>) {
                        return x;
                    }
                },
                std::move(arg)));
        }
        return TermArrayType{std::move(tuple)};
    }

    //! Negate a term/theory term.
    template <bool plain_term>
    [[nodiscard]] auto negate(Location const &loc, std::conditional_t<plain_term, Term, TheoryTerm> term) const
        -> std::conditional_t<plain_term, Term, TheoryTerm> {
        if constexpr (plain_term) {
            return TermUnary{loc, UnaryOperator::minus, std::move(term)};
        } else {
            return TheoryTermFunction{loc, ctx_->store().string_ref("-"), Util::make_vec<TheoryTerm>(std::move(term))};
        }
    }

    //! Transform a symbol into a term/theory term.
    template <bool plain_term>
    [[nodiscard]] auto map_symbol(Location const &loc, Symbol const &sym) const
        -> std::optional<std::variant<std::conditional_t<plain_term, Term, TheoryTerm>, Symbol>> {
        using TermType = std::conditional_t<plain_term, Term, TheoryTerm>;
        using TermSymbolType = std::conditional_t<plain_term, TermSymbol, TheoryTermSymbol>;
        using TermVariableType = std::conditional_t<plain_term, TermVariable, TheoryTermVariable>;
        switch (sym.type()) {
            case SymbolType::function: {
                if (sym.args().empty()) {
                    if (auto param = ctx_->is_param(sym.name()); param) {
                        auto ret = TermType{TermVariableType{loc, var(param.value())}};
                        if (sym.has_sign()) {
                            return negate<plain_term>(loc, std::move(ret));
                        }
                        return ret;
                    }
                    if (auto value = ctx_->is_const(sym.name()); value) {
                        if (!sym.has_sign()) {
                            return *value;
                        }
                        if (auto res = evaluate(ctx_->store(), UnaryOperator::minus, *value); res) {
                            return *res;
                        }
                        // NOTE: plain terms are evaluated as an empty pool later
                        return negate<plain_term>(loc, TermSymbolType{loc, *value});
                    }
                    break;
                }
                if (auto res_args = map_args<plain_term>(loc, sym.args()); res_args) {
                    return std::visit(
                        [this, &loc, &sym]<class T>(T tuple) -> std::variant<TermType, Symbol> {
                            if constexpr (std::is_same_v<T, SymbolVec>) {
                                return ctx_->store().fun_ref(sym.name(), std::move(tuple), sym.has_sign());
                            }
                            if constexpr (plain_term) {
                                if constexpr (std::is_same_v<T, ArgumentTuple>) {
                                    auto ret = Term{TermFunction{
                                        loc,
                                        sym.name(),
                                        Util::make_vec<ArgumentTuple>(std::move(tuple)),
                                        false,
                                    }};
                                    if (sym.has_sign()) {
                                        return negate<plain_term>(loc, std::move(ret));
                                    }
                                    return ret;
                                }
                            } else {
                                if constexpr (std::is_same_v<T, TheoryTermArray>) {
                                    auto ret = TheoryTerm{TheoryTermFunction{loc, sym.name(), {std::move(tuple)}}};
                                    if (sym.has_sign()) {
                                        return negate<plain_term>(loc, std::move(ret));
                                    }
                                    return ret;
                                }
                            }
                        },
                        std::move(res_args).value());
                }
                break;
            }
            case SymbolType::tuple: {
                if (auto res_args = map_args<plain_term>(loc, sym.args()); res_args) {
                    return std::visit(
                        [this, &loc]<class T>(T tuple) -> std::variant<TermType, Symbol> {
                            if constexpr (std::is_same_v<T, SymbolVec>) {
                                return ctx_->store().tup_ref(std::move(tuple));
                            }
                            if constexpr (plain_term) {
                                if constexpr (std::is_same_v<T, ArgumentTuple>) {
                                    return TermTuple{loc, Util::make_vec<TupleElement>(std::move(tuple))};
                                }
                            } else {
                                if constexpr (std::is_same_v<T, TheoryTermArray>) {
                                    return TheoryTermTuple{loc, TheoryTermTupleType::tuple, std::move(tuple)};
                                }
                            }
                        },
                        std::move(res_args).value());
                }
                break;
            }
            case SymbolType::inf:
            case SymbolType::sup:
            case SymbolType::number:
            case SymbolType::string: {
                break;
            }
        }
        return std::nullopt;
    }

  private:
    using Transformer::do_transform;

    [[nodiscard]] auto do_transform(TermSymbol const &term) const -> std::optional<Term> override {
        auto sym = map_symbol<true>(term.loc(), term.value());
        if (sym.has_value()) {
            return std::visit(
                [&term]<class T>(T const &x) -> Term {
                    if constexpr (std::is_same_v<T, Symbol>) {
                        return term.update(a_value = x);
                    }
                    if constexpr (std::is_same_v<T, Term>) {
                        return x;
                    }
                },
                sym.value());
        }
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(TermFunction const &term) const -> std::optional<Term> override {
        if (term.pool().size() != 1) {
            throw std::runtime_error("unpool has to be called before substituting parameters");
        }
        if (!is_identifier(term)) {
            return rewrite(term, a_pool);
        }
        if (auto param = ctx_->is_param(term.name()); param) {
            return TermVariable{term.loc(), var(param.value())};
        }
        if (auto value = ctx_->is_const(term.name()); value) {
            return TermSymbol{term.loc(), *value};
        }
        return std::nullopt;
    }

    // theory

    template <bool HasSign>
    [[nodiscard]] auto rewrite_theory_atom(TheoryAtom<HasSign> const &atom) const
        -> std::optional<std::conditional_t<HasSign, BdLit, HdLit>> {
        if (!is_signed_identifier(atom.name())) {
            return rewrite(atom, a_name, a_elems, a_rhs);
        }
        return rewrite(atom, a_elems, a_rhs);
    }

    [[nodiscard]] auto do_transform(HdLitTheoryAtom const &atom) const -> std::optional<HdLit> override {
        return rewrite_theory_atom(atom);
    }

    [[nodiscard]] auto do_transform(BdLitTheoryAtom const &atom) const -> std::optional<BdLit> override {
        return rewrite_theory_atom(atom);
    }

    [[nodiscard]] auto do_transform(TheoryTermFunction const &term) const -> std::optional<TheoryTerm> override {
        if (term.args().empty()) {
            if (auto param = ctx_->is_param(term.name()); param) {
                return TheoryTermVariable{term.loc(), var(param.value())};
            }
            if (auto value = ctx_->is_const(term.name()); value) {
                return TheoryTermSymbol{term.loc(), *value};
            }
        }
        return rewrite(term, a_args);
    }

    [[nodiscard]] auto do_transform(TheoryTermSymbol const &term) const -> std::optional<TheoryTerm> override {
        auto sym = map_symbol<false>(term.loc(), term.value());
        if (sym.has_value()) {
            return std::visit(
                [&term]<class T>(T const &x) -> TheoryTerm {
                    if constexpr (std::is_same_v<T, Symbol>) {
                        return term.update(a_value = x);
                    }
                    if constexpr (std::is_same_v<T, TheoryTerm>) {
                        return x;
                    }
                },
                sym.value());
        }
        return std::nullopt;
    }

    // literal

    [[nodiscard]] auto do_transform(LitSymbolic const &lit) const -> std::optional<Lit> override {
        if (!is_signed_identifier(lit.term())) {
            return rewrite(lit, a_term);
        }
        return std::nullopt;
    }

    // statement

    [[nodiscard]] auto do_transform(StmProject const &stm) const -> std::optional<Stm> override {
        if (!is_signed_identifier(stm.atom())) {
            return rewrite(stm, a_atom, a_body);
        }
        return rewrite(stm, a_body);
    }

    [[nodiscard]] auto do_transform(StmExternal const &stm) const -> std::optional<Stm> override {
        if (!is_signed_identifier(stm.atom())) {
            return rewrite(stm, a_atom, a_body, a_type);
        }
        return rewrite(stm, a_body, a_type);
    }

    [[nodiscard]] auto do_transform(StmHeuristic const &stm) const -> std::optional<Stm> override {
        if (!is_signed_identifier(stm.atom())) {
            return rewrite(stm, a_atom, a_body, a_weight, a_prio, a_type);
        }
        return rewrite(stm, a_body, a_weight, a_prio, a_type);
    }

    RewriteContext *ctx_;
};

class UnmapParams final : public Transformer {
  public:
    UnmapParams(SymbolStore &store, ParamUnmap const &map) : store_{&store}, map_{&map} {}

  private:
    using Transformer::do_transform;

    // term

    [[nodiscard]] auto do_transform(TermVariable const &term) const -> std::optional<Term> override {
        if (auto it = map_->find(term.name()); it != map_->end()) {
            return TermSymbol{term.loc(), store_->fun_ref(*it.value(), {}, false)};
        }
        return std::nullopt;
    }

    // theory

    [[nodiscard]] auto do_transform(TheoryTermVariable const &term) const -> std::optional<TheoryTerm> override {
        if (auto it = map_->find(term.name()); it != map_->end()) {
            return TheoryTermSymbol{term.loc(), store_->fun_ref(*it.value(), {}, false)};
        }
        return std::nullopt;
    }

    SymbolStore *store_;
    ParamUnmap const *map_;
};

class Collect final : public Visitor {
  public:
    explicit Collect(StringSet &ids) : ids_{&ids} {}

    //! Collect the identifiers in a symbol.
    void collect(Symbol const &sym) const {
        switch (sym.type()) {
            case SymbolType::function: {
                if (sym.args().empty()) {
                    ids_->emplace(sym.name());
                } else {
                    for (auto const &arg : sym.args()) {
                        collect(arg);
                    }
                }
                break;
            }
            case SymbolType::tuple: {
                for (auto const &arg : sym.args()) {
                    collect(arg);
                }
                break;
            }
            case SymbolType::inf:
            case SymbolType::sup:
            case SymbolType::number:
            case SymbolType::string: {
                break;
            }
        }
    }

  private:
    using Visitor::do_visit;

    void do_visit(TermSymbol const &term) const override { collect(term.value()); }

    void do_visit(TermFunction const &term) const override {
        if (term.pool().size() != 1) {
            throw std::runtime_error("unpool has to be called before substituting parameters");
        }
        if (is_identifier(term)) {
            ids_->emplace(term.name());
        } else {
            visit(term.pool());
        }
    }

    // theory

    void do_visit(TheoryTermSymbol const &term) const override { collect(term.value()); }

    void do_visit(TheoryTermFunction const &term) const override {
        if (term.args().empty()) {
            ids_->emplace(term.name());
        } else {
            visit(term.args());
        }
    }

    template <bool HasSign> void visit_theory_atom(TheoryAtom<HasSign> const &atom) const {
        // NOTE: only the arguments of theory atom names can contain identifiers
        if (!is_signed_identifier(atom.name())) {
            visit(atom.name());
        }
        visit(atom.elems(), atom.rhs());
    }

    void do_visit(HdLitTheoryAtom const &atom) const override { visit_theory_atom(atom); }

    void do_visit(BdLitTheoryAtom const &atom) const override { visit_theory_atom(atom); }

    // literal

    void do_visit(LitSymbolic const &lit) const override {
        if (!is_signed_identifier(lit.term())) {
            visit(lit.term());
        }
    }

    // statement

    void do_visit(StmProject const &stm) const override {
        if (!is_signed_identifier(stm.atom())) {
            visit(stm.atom());
        }
        visit(stm.body());
    }

    void do_visit(StmExternal const &stm) const override {
        if (!is_signed_identifier(stm.atom())) {
            visit(stm.atom());
        }
        visit(stm.body(), stm.type());
    }

    void do_visit(StmHeuristic const &stm) const override {
        if (!is_signed_identifier(stm.atom())) {
            visit(stm.atom());
        }
        visit(stm.body(), stm.weight(), stm.prio(), stm.type());
    }

    StringSet *ids_;
};

//! Get the variables whose undefined terms remove the whole expression.
//!
//! In a statement, these are the global variables because undefined terms in
//! elements of aggregates and conditional literals only remove the element.
//! In an element, these are all variables.
template <class T> auto strict_variables(T const &x) -> VariableSet {
    if constexpr (std::is_same_v<T, Stm>) {
        return select_variables(x, VariableContext::global);
    } else if constexpr (std::is_same_v<T, HdLitDisjunctionElement>) {
        return std::visit([](auto const &lit) { return select_variables(lit); }, x);
    } else {
        return select_variables(x);
    }
}

class AssignmentSubstituter final : public Transformer {
  public:
    explicit AssignmentSubstituter(Util::unordered_map<String, Term> const &rep) : rep_{&rep} {}

  private:
    using Transformer::do_transform;

    [[nodiscard]] auto do_transform(TermVariable const &term) const -> std::optional<Term> override {
        if (auto it = rep_->find(term.name()); it != rep_->end()) {
            return it->second;
        }
        return std::nullopt;
    }

    Util::unordered_map<String, Term> const *rep_;
};

class AssignmentRemover final : public Transformer {
  public:
    explicit AssignmentRemover(Util::unordered_map<String, Term> &rep, StringSet const &blocked,
                               StringSet const &numeric, StringSet const &kept)
        : blocked_{&blocked}, numeric_{&numeric}, kept_{&kept}, rep_{&rep} {}

  private:
    using Transformer::do_transform;

    [[nodiscard]] auto do_transform([[maybe_unused]] HdLitTheoryAtom const &lit) const
        -> std::optional<HdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] HdLitSetAggregate const &lit) const
        -> std::optional<HdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] HdLitAggregate const &lit) const -> std::optional<HdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] HdLitDisjunction const &lit) const
        -> std::optional<HdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] BdLitTheoryAtom const &lit) const
        -> std::optional<BdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] BdLitSetAggregate const &lit) const
        -> std::optional<BdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] BdLitAggregate const &lit) const -> std::optional<BdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] BdLitConjunction const &lit) const
        -> std::optional<BdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] BdLitSort const &lit) const -> std::optional<BdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(LitComparison const &lit) const -> std::optional<Lit> override {
        // NOTE: simplification leaves negated comparisons and chains only in
        // parts kept for the safety check, which are not assignments
        if (lit.sign() != Sign::none || lit.rhs().size() != 1) {
            return std::nullopt;
        }
        auto const &[rel, rhs] = lit.rhs().front();
        // NOTE: equality is symmetric, so either side can be the assigned variable
        if (rel != Relation::equal || (!assign(lit.lhs(), rhs) && !assign(rhs, lit.lhs()))) {
            return std::nullopt;
        }
        return LitBool{lit.loc(), Sign::none, true};
    }

    //! Record the assignment of a term to a variable if it can be substituted.
    [[nodiscard]] auto assign(Term const &lhs, Term const &rhs) const -> bool {
        auto const *var = get_if<TermVariable>(&lhs);
        // NOTE: parameters are bound from outside and cannot be assigned
        if (var == nullptr || var->name().starts_with("$") || !is_matchable(rhs) || !check(var->name(), rhs)) {
            return false;
        }
        rep_->emplace(var->name(), rhs);
        return true;
    }

    [[nodiscard]] auto check(String name, Term const &rhs) const -> bool {
        bool status = !rep_->contains(name) && !blocked_->contains(name) && !kept_->contains(name) &&
                      (!numeric_->contains(name) || !never_numeric(rhs));
        auto visit = [&, this](auto const &term) {
            if (status) {
                visit_variables(term, [&, this]([[maybe_unused]] auto const &loc, String var) {
                    if (name == var || rep_->contains(var)) {
                        status = false;
                    }
                });
            }
        };
        visit(rhs);
        for (auto const &[var, term] : *rep_) {
            visit(term);
        }
        return status;
    }
    StringSet const *blocked_;
    StringSet const *numeric_;
    StringSet const *kept_;
    Util::unordered_map<String, Term> *rep_;
};

//! Collect variables that are operands of arithmetic operations or intervals.
class ArithmeticVariables final : public Visitor {
  public:
    explicit ArithmeticVariables(StringSet &vars) : vars_{&vars} {}

  private:
    using Visitor::do_visit;

    void add(Term const &term) const {
        if (auto const *var = std::get_if<TermVariable>(&term); var != nullptr) {
            vars_->emplace(var->name());
        }
    }

    void do_visit(TermAbs const &term) const override {
        for (auto const &arg : term.pool()) {
            add(arg);
        }
        Visitor::do_visit(term);
    }

    void do_visit(TermUnary const &term) const override {
        add(*term.rhs());
        Visitor::do_visit(term);
    }

    void do_visit(TermBinary const &term) const override {
        add(*term.lhs());
        add(*term.rhs());
        Visitor::do_visit(term);
    }

    StringSet *vars_;
};

class BlockedTheoryVars final : public Visitor {
  public:
    explicit BlockedTheoryVars(StringSet &vars) : vars_{&vars} {}

  private:
    using Visitor::do_visit;

    template <bool HasSign> void visit_theory_atom(TheoryAtom<HasSign> const &atom) const {
        auto block = [&]([[maybe_unused]] Location const &loc, String const &var) { vars_->emplace(var); };
        // NOTE: the tuples of elements are theory terms, too, and global
        // variables occurring in them cannot be substituted either
        for (auto const &elem : atom.elems()) {
            for (auto const &term : elem.tuple()) {
                visit_variables(term, block);
            }
        }
        if (auto const &rhs = atom.rhs()) {
            visit_variables(rhs->term(), block);
        }
    }

    void do_visit(HdLitTheoryAtom const &atom) const override { visit_theory_atom(atom); }

    void do_visit(BdLitTheoryAtom const &atom) const override { visit_theory_atom(atom); }

    StringSet *vars_;
};

//! Get the variables of a statement or element in its scope.
//!
//! These are the global variables of statements and all variables of
//! elements.
template <class T> auto scope_variables(T const &x) -> VariableSet {
    if constexpr (std::is_same_v<T, Stm>) {
        return select_variables(x, VariableContext::global);
    } else if constexpr (requires(VarVisitFun fun) { visit_variables(x, fun); }) {
        return select_variables(x);
    } else {
        // elements that are variants of conditional literals and literals
        return std::visit([](auto const &y) { return select_variables(y); }, x);
    }
}

//! Remove assignments from the given expression and substitute the assigned
//! variables.
//!
//! Assignments of terms whose evaluation can fail are kept as checks if their
//! variables no longer occur where an undefined term removes the expression.
//!
//! Variables in numeric are not substituted by terms that are never numbers.
//!
//! An assignment X=t is also kept if a variable of t would no longer occur in
//! its scope. For statements, the variables of t have to remain global. For
//! elements, they have to remain in the element unless they are global (given
//! by outer). Otherwise, unsafe variables could disappear or global variables
//! could become local.
template <class T>
auto remove_assignments(T const &x, StringSet const &blocked, StringSet const &numeric,
                        VariableSet const *outer = nullptr) -> std::optional<T> {
    auto kept = StringSet{};
    auto rep = Util::unordered_map<String, Term>{};
    while (true) {
        rep.clear();
        auto rem = AssignmentRemover{rep, blocked, numeric, kept}.transform(x);
        if (!rem) {
            return std::nullopt;
        }
        auto vars = strict_variables(*rem);
        auto size = kept.size();
        for (auto const &[var, term] : rep) {
            if (!vars.contains(var) && !has_unique_value(term)) {
                kept.emplace(var);
            }
        }
        if (kept.size() != size) {
            continue;
        }
        auto sub = AssignmentSubstituter{rep}.transform(*rem);
        auto const &res = sub ? *sub : *rem;
        auto scope = scope_variables(res);
        for (auto const &[var, term] : rep) {
            visit_variables(term, [&]([[maybe_unused]] Location const &loc, String const &term_var) {
                if (!scope.contains(term_var) && (outer == nullptr || !outer->contains(term_var))) {
                    kept.emplace(var);
                }
            });
        }
        if (kept.size() == size) {
            return sub ? std::move(sub) : std::move(rem);
        }
    }
}

class LocalRemover final : public Transformer {
  public:
    explicit LocalRemover(StringSet const &blocked, StringSet const &numeric)
        : blocked_{&blocked}, numeric_{&numeric} {}

  private:
    using Transformer::do_transform;

    template <class T> [[nodiscard]] auto remove_local(T const &elem) const -> std::optional<T> {
        return remove_assignments(elem, *blocked_, *numeric_, blocked_);
    }

    [[nodiscard]] auto do_transform(HdLitDisjunctionElement const &elem) const
        -> std::optional<HdLitDisjunctionElement> override {
        return remove_local(elem);
    }

    [[nodiscard]] auto do_transform(HdLitAggregateElement const &elem) const
        -> std::optional<HdLitAggregateElement> override {
        return remove_local(elem);
    }

    [[nodiscard]] auto do_transform(BdLitAggregateElement const &elem) const
        -> std::optional<BdLitAggregateElement> override {
        return remove_local(elem);
    }

    [[nodiscard]] auto do_transform(SetAggregateElement const &elem) const
        -> std::optional<SetAggregateElement> override {
        return remove_local(elem);
    }

    [[nodiscard]] auto do_transform(CondLit const &elem) const -> std::optional<CondLit> override {
        return remove_local(elem);
    }

    [[nodiscard]] auto do_transform(TheoryElement const &elem) const -> std::optional<TheoryElement> override {
        // NOTE: protect theory term variables because they cannot be
        // substituted by arbitrary terms
        auto blocked = *blocked_;
        for (auto const &term : elem.tuple()) {
            visit_variables(term,
                            [&]([[maybe_unused]] Location const &loc, String const &var) { blocked.emplace(var); });
        }
        return remove_assignments(elem, blocked, *numeric_, blocked_);
    }

    StringSet const *blocked_;
    StringSet const *numeric_;
};

//! Count the local variables of elements.
class LocalVariableCounter final : public Visitor {
  public:
    explicit LocalVariableCounter(VariableSet const &global, size_t &count) : global_{&global}, count_{&count} {}

  private:
    using Visitor::do_visit;

    template <class E> void count_local(E const &elem) const {
        for (auto const &var : select_variables(elem)) {
            if (!global_->contains(var)) {
                ++*count_;
            }
        }
    }

    void do_visit(CondLit const &lit) const override { count_local(lit); }
    void do_visit(SetAggregateElement const &elem) const override { count_local(elem); }
    void do_visit(HdLitAggregateElement const &elem) const override { count_local(elem); }
    void do_visit(BdLitAggregateElement const &elem) const override { count_local(elem); }
    void do_visit(TheoryElement const &elem) const override { count_local(elem); }
    void do_visit(OptimizeElement const &elem) const override { count_local(elem); }

    VariableSet const *global_;
    size_t *count_;
};

//! Count the variables of a statement per scope.
//!
//! This is the number of global variables plus the number of local variables
//! of each element. Substituting a variable decreases the count while each
//! auxiliary variable introduced by simplification increases it.
[[maybe_unused]] auto count_scoped_variables(Stm const &stm) -> size_t {
    auto global = select_variables(stm, VariableContext::global);
    auto count = global.size();
    LocalVariableCounter{global, count}.visit(stm);
    return count;
}

} // namespace

[[nodiscard]] auto map_params(RewriteContext &ctx, Term const &term) -> std::optional<Term> {
    if (ctx.has_params()) {
        return MapParams{ctx}.transform(term);
    }
    return std::nullopt;
}

[[nodiscard]] auto map_params(RewriteContext &ctx, Lit const &lit) -> std::optional<Lit> {
    if (ctx.has_params()) {
        return MapParams{ctx}.transform(lit);
    }
    return std::nullopt;
}

[[nodiscard]] auto map_params(RewriteContext &ctx, HdLit const &lit) -> std::optional<HdLit> {
    if (ctx.has_params()) {
        return MapParams{ctx}.transform(lit);
    }
    return std::nullopt;
}

[[nodiscard]] auto map_params(RewriteContext &ctx, BdLit const &lit) -> std::optional<BdLit> {
    if (ctx.has_params()) {
        return MapParams{ctx}.transform(lit);
    }
    return std::nullopt;
}

[[nodiscard]] auto map_params(RewriteContext &ctx, Stm const &stm) -> std::optional<Stm> {
    if (ctx.has_params()) {
        return MapParams{ctx}.transform(stm);
    }
    return std::nullopt;
}

[[nodiscard]] auto map_params(RewriteContext &ctx, Location const &loc, Symbol const &sym)
    -> std::variant<Symbol, Stm> {
    if (!ctx.has_params() || (sym.type() == SymbolType::function && sym.args().empty())) {
        return sym;
    }
    if (auto res_sym = MapParams{ctx}.map_symbol<true>(loc, sym); res_sym) {
        return std::visit(
            [&loc]<class T>(T x) -> std::variant<Symbol, Stm> {
                if constexpr (std::is_same_v<T, Symbol>) {
                    return x;
                }
                if constexpr (std::is_same_v<T, Term>) {
                    return StmRule{loc, HdLitSimple{LitSymbolic{loc, Sign::none, std::move(x)}},
                                   Util::make_vec<BdLit>()};
                }
            },
            std::move(res_sym).value());
    }
    return sym;
}

[[nodiscard]] auto unmap_params(SymbolStore &store, ParamUnmap const &map, Stm const &stm) -> std::optional<Stm> {
    if (!map.empty()) {
        return UnmapParams{store, map}.transform(stm);
    }
    return std::nullopt;
}

void collect_ids(Symbol const &sym, StringSet &ids) {
    if (sym.type() != SymbolType::function || !sym.args().empty()) {
        Collect{ids}.collect(sym);
    }
}

void collect_ids(Stm const &stm, StringSet &ids) {
    Collect{ids}(stm);
}

auto substitute(RewriteContext &ctx, Stm const &stm) -> Util::ResultState<Stm, TruthValue> {
    // NOTE: protect theory term variables because they cannot be
    // substituted by arbitrary terms
    StringSet blocked;
    BlockedTheoryVars{blocked}.visit(stm);
    // NOTE: in keep mode, substituting a term that is never a number into an
    // arithmetic operation would turn a removed part that is kept into a part
    // whose variables cannot be bound anymore
    StringSet numeric;
    if (ctx.keep_parts()) {
        ArithmeticVariables{numeric}.visit(stm);
    }
    auto res_sub = remove_assignments(stm, blocked, numeric);
    if (!res_sub) {
        VariableSet global = select_variables(stm, VariableContext::global);
        res_sub = LocalRemover{global, numeric}.transform(stm);
    }
    auto res_smp = SimplifyResult<Stm>{TruthValue::unknown};
    if (res_sub) {
        res_smp = simplify(ctx, *res_sub);
        if (!res_smp.value) {
            res_smp.value = *std::move(res_sub);
        }
        // NOTE: substitution inserts matchable terms where the variables
        // occur. Simplifying the result never needs more auxiliary variables
        // than the substitution removes, which ensures that repeated
        // substitution terminates.
        assert(count_scoped_variables(*res_smp.value) < count_scoped_variables(stm));
    }
    return res_smp;
}

} // namespace CppClingo::Input
