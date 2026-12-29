#include <clingo/input/rewrite/compute_bounds.hh>

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/iesolver.hh>

#include <clingo/util/result.hh>
#include <clingo/util/type_traits.hh>
#include <clingo/util/unordered_set.hh>

#include <span>
#include <utility>

namespace CppClingo::Input {

namespace {

//! Struct to indicate whether there is a relation literal (or interval) that asserts a bound.
struct BoundState {
    uint8_t lower : 1 = 0;
    uint8_t upper : 1 = 0;
    uint8_t both : 1 = 0;

    //! Check if the given bound is covered.
    [[nodiscard]] auto value(IEInterval::Type type) const -> bool {
        if (both == 1) {
            return true;
        }
        switch (type) {
            case IEInterval::Lower: {
                return lower == 1;
            }
            case IEInterval::Upper: {
                break;
            }
        }
        return upper == 1;
    }

    //! Mark a bound as covered.
    void set_value(IEInterval::Type type) {
        switch (type) {
            case IEInterval::Lower: {
                lower = 1;
                break;
            }
            case IEInterval::Upper: {
                upper = 1;
                break;
            }
        }
    }
};
using BoundStateMap = std::vector<BoundState>;

//! Compare two numbers according to the given relation and return a comparator.
[[nodiscard]] auto cmp(Number const &a, Relation rel, Number const &b) -> bool {
    auto cmp = compare(a, b);
    switch (rel) {
        case Relation::equal: {
            return cmp == 0;
        }
        case Relation::not_equal: {
            return cmp != 0;
        }
        case Relation::less: {
            return cmp < 0;
        }
        case Relation::less_equal: {
            return cmp <= 0;
        }
        case Relation::greater: {
            return cmp > 0;
        }
        case Relation::greater_equal: {
            break;
        }
    }
    return cmp >= 0;
}

//! Flip the given bound type.
[[nodiscard]] auto flip(IEInterval::Type type) -> IEInterval::Type {
    switch (type) {
        case IEInterval::Lower: {
            return IEInterval::Upper;
        }
        case IEInterval::Upper: {
            break;
        }
    }
    return IEInterval::Lower;
}

//! A side of a comparison.
//!
//! Inequalities are solved over the integers but variables can also be bound
//! to other symbols, which are either smaller or greater than all numbers.
//! Integer reasoning remains sound for comparisons between plain variables
//! like `X < Y` in this order. It is not for negated variables: the negation
//! `-X` of a function `X` is again a function and greater than all numbers.
struct Side {
    //! The variable if the side is a variable possibly preceded by minus signs.
    String var;
    //! Whether there is a minus sign in front of the variable.
    bool minus = false;
};

//! A set of variable names.
using NameSet = Util::unordered_set<String>;

//! Extract (and classify) linear terms from terms.
class ExtractTerms {
  public:
    //! Construct the extractor.
    //!
    //! If given, the side records a variable on the top-level of the term and
    //! the set of numeric variables records variables occurring in arithmetic
    //! operations, which can only be bound to numbers.
    explicit ExtractTerms(IETermVec &terms, bool add = true, Side *side = nullptr, NameSet *numeric = nullptr)
        : terms_{&terms}, side_{side}, numeric_{numeric}, add_{add} {}

    auto operator()(Term const &term) const -> bool { return std::visit(*this, term); }

    auto operator()([[maybe_unused]] auto const &term) const -> bool { return false; }

    auto operator()(TermVariable const &term) const -> bool {
        if (side_ != nullptr) {
            side_->var = term.name();
        } else if (numeric_ != nullptr) {
            numeric_->emplace(term.name());
        }
        auto x = IETerm{Number{1}, term.name()};
        if (!add_) {
            x.coefficient *= -1;
        }
        add_term(*terms_, std::move(x));
        return true;
    }

    auto operator()(TermSymbol const &term) const -> bool {
        if (term.value().type() == SymbolType::number) {
            auto x = IETerm{term.value().num(), String{}};
            if (!add_) {
                x.coefficient *= -1;
            }
            add_term(*terms_, std::move(x));
            return true;
        }
        return false;
    }

    auto operator()(TermUnary const &term) const -> bool {
        if (term.op() == UnaryOperator::minus) {
            if (side_ != nullptr) {
                side_->minus = true;
            }
            return ExtractTerms{*terms_, !add_, side_, numeric_}(*term.rhs());
        }
        return false;
    }

    auto operator()(TermBinary const &term) const -> bool {
        // NOTE: the operands of arithmetic operations are numbers
        switch (term.op()) {
            case BinaryOperator::minus: {
                return nested_(*terms_, add_)(*term.lhs()) && nested_(*terms_, !add_)(*term.rhs());
            }
            case BinaryOperator::plus: {
                return nested_(*terms_, add_)(*term.lhs()) && nested_(*terms_, add_)(*term.rhs());
            }
            case BinaryOperator::times: {
                IETermVec lhs;
                IETermVec rhs;
                auto fixed_lhs = Number{0};
                auto fixed_rhs = Number{0};
                auto ret_lhs = nested_(lhs, true)(*term.lhs());
                auto ret_rhs = nested_(rhs, true)(*term.rhs());
                if (!ret_lhs && !ret_rhs) {
                    return false;
                }
                if (ret_lhs) {
                    fixed_lhs = simplify(lhs);
                }
                if (ret_rhs) {
                    fixed_rhs = simplify(rhs);
                }
                if (!ret_rhs) {
                    return lhs.empty() && fixed_lhs == 0;
                }
                if (!ret_lhs) {
                    return rhs.empty() && fixed_rhs == 0;
                }
                auto fixed = fixed_lhs * fixed_rhs;
                if (!add_) {
                    fixed *= -1;
                }
                add_term(*terms_, IETerm{std::move(fixed), String{}});
                if (!lhs.empty()) {
                    lhs.swap(rhs);
                    fixed_lhs.swap(fixed_rhs);
                }
                if (lhs.empty()) {
                    for (auto &x : rhs) {
                        x.coefficient *= fixed_lhs;
                        if (!add_) {
                            x.coefficient *= -1;
                        }
                        add_term(*terms_, std::move(x));
                    }
                    return true;
                }
                return false;
            }
            default: {
                return false;
            }
        }
        return true;
    }

  private:
    //! Get an extractor for the operand of an arithmetic operation.
    [[nodiscard]] auto nested_(IETermVec &terms, bool add) const -> ExtractTerms {
        return ExtractTerms{terms, add, nullptr, numeric_};
    }

    IETermVec *terms_;
    Side *side_;
    NameSet *numeric_;
    bool add_;
};

//! Check whether a comparison is neither negated nor a chain.
//!
//! Simplification normalizes comparisons, but it keeps other comparisons in
//! parts kept for the safety check. They are ignored when computing bounds.
auto is_simple(LitComparison const &lit) -> bool {
    return lit.sign() == Sign::none && lit.rhs().size() == 1;
}

//! Extract inequalities from relation literals.
//!
//! Inequalities are collected first and only added to the solver by finish().
class ExtractInequalities {
  public:
    void operator()(Lit const &lit) { std::visit(*this, lit); }

    void operator()([[maybe_unused]] auto const &lit) {}

    void operator()(LitComparison const &lit) {
        if (!is_simple(lit)) {
            return;
        }
        auto const &rhs = lit.rhs().front();
        int bound = 0;
        // handle intervals
        //   X = u..t -> X - u >= 0
        //               t - X >= 0
        // (similarly for linear terms on the left-hand side)
        if (rhs.first == Relation::equal && is_interval(rhs.second)) {
            auto const &u = *std::get<TermBinary>(rhs.second).lhs();
            auto const &t = *std::get<TermBinary>(rhs.second).rhs();
            add_(lit.lhs(), u, bound);
            add_(t, lit.lhs(), bound);
            return;
        }
        // handle linear terms
        //   X >= Y -> X - Y >= 0
        //   X >  Y -> X - Y >= 1
        //   X <= Y -> Y - X >= 0
        //   X <  Y -> Y - X >= 1
        //   X =  Y -> X - Y >= 0
        //             Y - X >= 0
        //   X != Y -> cannot handle
        switch (rhs.first) {
            case Relation::greater: {
                bound = 1;
                [[fallthrough]];
            }
            case Relation::greater_equal: {
                add_(lit.lhs(), rhs.second, bound);
                break;
            }
            case Relation::less: {
                bound = 1;
                [[fallthrough]];
            }
            case Relation::less_equal: {
                add_(rhs.second, lit.lhs(), bound);
                break;
            }
            case Relation::equal: {
                add_(lit.lhs(), rhs.second, bound);
                add_(rhs.second, lit.lhs(), bound);
                break;
            }
            case Relation::not_equal: {
                break;
            }
        }
    }

    void operator()(BdLit const &lit) {
        if (auto const *slit = std::get_if<BdLitSimple>(&lit); slit != nullptr) {
            (*this)(slit->lit());
        }
    }

    //! Add the collected inequalities to the solver.
    //!
    //! Inequalities with a negated variable that might be bound to a function
    //! are dropped (see Side). A variable cannot be bound to a function if it
    //! occurs in an arithmetic operation or on the smaller side of an
    //! inequality whose greater side is a number.
    //!
    //! Returns the variables whose inequalities have been dropped. Their
    //! bounds do not account for the literals they occur in.
    [[nodiscard]] auto finish(IESolver &slv) -> NameSet {
        auto functions = NameSet{};
        for (auto const &ie : ies_) {
            for (auto const *side : {&ie.greater, &ie.smaller}) {
                if (!side->var.empty() && !numeric_.contains(side->var)) {
                    functions.emplace(side->var);
                }
            }
        }
        for (auto changed = true; changed;) {
            changed = false;
            for (auto const &ie : ies_) {
                if (!ie.greater.var.empty() && functions.contains(ie.greater.var)) {
                    continue;
                }
                changed = functions.erase(ie.smaller.var) > 0 || changed;
            }
        }
        auto negated = NameSet{};
        for (auto const &ie : ies_) {
            for (auto const *side : {&ie.greater, &ie.smaller}) {
                if (side->minus && functions.contains(side->var)) {
                    negated.emplace(side->var);
                }
            }
        }
        for (auto &ie : ies_) {
            if (!negated.contains(ie.greater.var) && !negated.contains(ie.smaller.var)) {
                slv.add(std::move(ie.ie));
            }
        }
        return negated;
    }

  private:
    //! An inequality greater - smaller >= bound.
    struct Pending {
        IE ie;
        Side greater;
        Side smaller;
    };

    //! Collect the inequality greater - smaller >= bound.
    void add_(Term const &greater, Term const &smaller, int bound) {
        auto ie = Pending{.ie = IE{.terms = {}, .bound = Number{bound}}, .greater = {}, .smaller = {}};
        if (ExtractTerms{ie.ie.terms, true, &ie.greater, &numeric_}(greater) &&
            ExtractTerms{ie.ie.terms, false, &ie.smaller, &numeric_}(smaller)) {
            ies_.emplace_back(std::move(ie));
        }
    }

    std::vector<Pending> ies_;
    NameSet numeric_;
};

//! Apply bounds modifying relation literals.
//!
//! The following comparisons are handled:
//! Number n in `X rel n` is adjusted according to relation and bounds.
//! Numbers n and m in `X = m..n` are adjusted according to bounds.
//! Unnecessary relations are dropped.
class ApplyBounds {
  public:
    ApplyBounds(IEDomain const &dom, NameSet const &dropped, BoundStateMap &states, SymbolStore &store)
        : dom_{&dom}, dropped_{&dropped}, states_{&states}, store_{&store} {}

    //! Mark the bounds implied by an interval literal t = l..u as covered.
    //!
    //! This has to be called for all literals before applying bounds so that
    //! the result does not depend on the order of the literals.
    void cover(Lit const &lit) const {
        if (auto const *cmp = std::get_if<LitComparison>(&lit); cmp != nullptr && is_simple(*cmp)) {
            auto const &[rel, rhs] = cmp->rhs().front();
            if (rel == Relation::equal && is_interval(rhs)) {
                cover_interval_(cmp->lhs(), std::get<TermBinary>(rhs));
            }
        }
    }

    auto operator()(Lit const &lit) const -> Util::ResultState<Lit> { return std::visit(*this, lit); }

    auto operator()([[maybe_unused]] auto const &lit) const -> Util::ResultState<Lit> { return {true}; }

    auto operator()(LitComparison const &lit) const -> Util::ResultState<Lit> {
        if (!is_simple(lit)) {
            return {true};
        }
        auto const &rhs = lit.rhs().front();
        auto make_symbol = [this](TermSymbol const &sym, auto const &bound) {
            if (sym.value().num() == bound) {
                return sym;
            }
            return TermSymbol{sym.loc(), store_->num_ref(bound)};
        };
        auto make_relation = [this, &lit](auto lhs, Relation rel, Location loc, auto bound) {
            return lit.update(a_lhs = std::move(lhs), a_rhs = Util::make_vec<Guard>(Guard{
                                                          rel, TermSymbol{loc, store_->num_ref(std::move(bound))}}));
        };
        auto make_interval = [&lit](auto var, auto loc, auto u, auto v) -> Util::ResultState<Lit> {
            if (u.value() == v.value()) {
                return {
                    true,
                    lit.update(a_lhs = std::move(var), a_rhs = Util::make_vec<Guard>(Guard{Relation::equal, u})),
                };
            }
            return {
                true,
                lit.update(a_lhs = std::move(var), a_rhs = Util::make_vec<Guard>(Guard{Relation::equal,
                                                                                       TermBinary{
                                                                                           loc,
                                                                                           std::move(u),
                                                                                           BinaryOperator::dots,
                                                                                           std::move(v),
                                                                                       }})),
            };
        };
        if (rhs.first == Relation::equal && is_variable(lit.lhs()) && is_interval(rhs.second)) {
            auto const *var = std::get_if<TermVariable>(&lit.lhs());
            auto it = find_(var->name());
            auto const *u = std::get_if<TermSymbol>(&std::get<TermBinary>(rhs.second).lhs().get());
            auto const *t = std::get_if<TermSymbol>(&std::get<TermBinary>(rhs.second).rhs().get());
            // Note: in theory the lower/upper bounds could be refined even if only one of them is a number
            if (it == dom_->end() || u == nullptr || t == nullptr || u->value().type() != SymbolType::number ||
                t->value().type() != SymbolType::number) {
                return {true};
            }
            auto &state = states_->operator[](std::distance(dom_->begin(), it));
            if (state.both == 1) {
                return {false};
            }
            state.both = 1;
            auto res_u = std::optional<TermSymbol>{};
            if (u->value().num() < it->second.value(IEInterval::Lower)) {
                res_u = make_symbol(*u, it->second.value(IEInterval::Lower));
            }
            auto res_t = std::optional<TermSymbol>{};
            if (t->value().num() > it->second.value(IEInterval::Upper)) {
                res_t = make_symbol(*t, it->second.value(IEInterval::Upper));
            }
            if (res_u || res_t) {
                return make_interval(lit.lhs(), location(rhs.second), res_u.value_or(*u), res_t.value_or(*t));
            }
            return {true};
        }
        // Result=true  => keep
        // Result=false => drop
        // has value    => replace
        auto update_bound = [this, &make_symbol, &make_relation,
                             &make_interval](auto const &lhs, Relation rel, auto const &rhs) -> Util::ResultState<Lit> {
            auto const *var = std::get_if<TermVariable>(&lhs);
            auto const *sym = std::get_if<TermSymbol>(&rhs);
            // Note: non-integer bounds could also be handled
            if (var == nullptr || sym == nullptr || sym->value().type() != SymbolType::number) {
                return {true};
            }
            auto it = find_(var->name());
            if (it == dom_->end()) {
                return {true};
            }
            auto &state = states_->operator[](std::distance(dom_->begin(), it));
            auto bound_type = IEInterval::Lower;
            switch (rel) {
                case Relation::greater:
                case Relation::greater_equal: {
                    bound_type = IEInterval::Lower;
                    break;
                }
                case Relation::less:
                case Relation::less_equal: {
                    bound_type = IEInterval::Upper;
                    break;
                }
                case Relation::equal: {
                    if (state.both == 1) {
                        return {false};
                    }
                    state.both = 1;
                    return {true};
                }
                case Relation::not_equal: {
                    return {true};
                }
            }
            // drop if covered
            if (state.value(bound_type)) {
                return {false};
            }
            // ignore if not bounded
            if (!it->second.has_value(bound_type)) {
                return {true};
            }
            auto bound = it->second.value(bound_type);
            if (it->second.has_value(flip(bound_type))) {
                state.both = 1;
                return make_interval(*var, location(rhs), make_symbol(*sym, it->second.value(IEInterval::Lower)),
                                     make_symbol(*sym, it->second.value(IEInterval::Upper)));
            }
            // mark as covered
            state.set_value(bound_type);
            // update if changed
            if (cmp(bound, rel, sym->value().num() + Number{bound_type == IEInterval::Lower ? 1 : -1})) {
                auto res_rel = bound_type == IEInterval::Lower ? Relation::greater_equal : Relation::less_equal;
                return {true, make_relation(lhs, res_rel, location(rhs), std::move(bound))};
            }
            return {true};
        };
        if (auto res = update_bound(lit.lhs(), rhs.first, rhs.second); !res.state || res.value) {
            return res;
        }
        return update_bound(rhs.second, flip(rhs.first), lit.lhs());
    }

  private:
    //! Mark the bounds implied by t = l..u as covered.
    //!
    //! The literal implies t - l >= 0 and u - t >= 0.
    void cover_interval_(Term const &lhs, TermBinary const &rng) const {
        cover_(lhs, *rng.lhs());
        cover_(*rng.rhs(), lhs);
    }

    //! Mark the bound of a variable as covered if it is implied by a >= b.
    //!
    //! This is the case if a - b is of form c*X+k and the value of X just
    //! outside of its bound violates the inequality.
    void cover_(Term const &a, Term const &b) const {
        auto terms = IETermVec{};
        if (!ExtractTerms{terms, true}(a) || !ExtractTerms{terms, false}(b)) {
            return;
        }
        auto offset = simplify(terms);
        if (terms.size() != 1) {
            return;
        }
        auto const &[coefficient, var] = terms.front();
        auto it = find_(var);
        auto type = coefficient > Number{0} ? IEInterval::Lower : IEInterval::Upper;
        if (it == dom_->end() || !it->second.has_value(type)) {
            return;
        }
        auto outside = it->second.value(type) + Number{type == IEInterval::Lower ? -1 : 1};
        if (coefficient * outside + offset < Number{0}) {
            states_->operator[](std::distance(dom_->begin(), it)).set_value(type);
        }
    }

    //! Find the domain of a variable whose bounds account for all its literals.
    [[nodiscard]] auto find_(String var) const -> IEDomain::const_iterator {
        return dropped_->contains(var) ? dom_->end() : dom_->find(var);
    }

    IEDomain const *dom_;
    NameSet const *dropped_;
    BoundStateMap *states_;
    SymbolStore *store_;
};

class ComputeBounds {
  public:
    explicit ComputeBounds(RewriteContext &ctx) : ctx_{&ctx} {}

    //! Compute bounds given a set of literals/body literals.
    //!
    //! If the inequalities are unsatisfiable, the literals are kept, `#false`
    //! is added, and so are the (possibly empty) intervals, which still bind
    //! variables when checking the safety of removed parts. Simplification
    //! then removes the literals. Empty intervals alone would not suffice
    //! because the conflict can stem from an inequality whose variables
    //! cancel.
    template <class Span> auto compute_bounds(IESolver &slv, Location const &loc, Span const &lits) {
        auto res_lits = Util::ResultVec{lits};
        // NOTE: a local view helps the static analyzer to see that both loops below iterate the same elements
        auto view = std::span{lits};

        // add inequalities to solver
        auto extract = ExtractInequalities{};
        for (auto const &lit : view) {
            extract(lit);
        }
        auto dropped = extract.finish(slv);

        // compute bounds
        auto satisfiable = slv.compute(ctx_->logger());
        unsatisfiable_ = unsatisfiable_ || !satisfiable;
        if (!satisfiable) {
            res_lits.keep_all();
            res_lits.append(Lit{LitBool{loc, Sign::none, false}});
        }
        auto const &dom = slv.domain();
        if (dom.empty()) {
            return res_lits;
        }

        // adjust relation literals in condition
        //
        // NOTE: Adjusting relation literals assumes consistent bounds.
        BoundStateMap states;
        states.resize(dom.size());
        if (satisfiable) {
            auto get_lit = [](auto const &lit) -> Lit const * {
                if constexpr (std::is_same_v<typename Span::value_type, BdLit>) {
                    auto const *sblit = std::get_if<BdLitSimple>(&lit);
                    return sblit != nullptr ? &sblit->lit() : nullptr;
                } else {
                    return &lit;
                }
            };
            auto apply = ApplyBounds{dom, dropped, states, ctx_->store()};
            for (auto const &lit : view) {
                if (auto const *slit = get_lit(lit); slit != nullptr) {
                    apply.cover(*slit);
                }
            }
            for (auto const &lit : view) {
                if (auto const *slit = get_lit(lit); slit != nullptr) {
                    auto res = apply(*slit);
                    if (!res.state) {
                        res_lits.remove();
                    } else {
                        res_lits.update(std::move(res.value));
                    }
                } else {
                    res_lits.keep();
                }
            }
        }

        // add relation literals to literals if required
        auto make_relation = [this, &loc](auto const &var, Relation rel, auto const &bound) -> Lit {
            auto term_var = TermVariable{loc, var};
            return LitComparison{loc, Sign::none, term_var,
                                 Util::make_vec<Guard>(Guard{rel, TermSymbol{loc, ctx_->store().num_ref(bound)}})};
        };
        auto make_interval = [this, &loc](auto var, Number const &u, Number const &v) -> Lit {
            auto term_var = TermVariable{loc, var};
            auto term_u = TermSymbol{loc, ctx_->store().num_ref(u)};
            if (u == v) {
                return LitComparison{loc, Sign::none, term_var, Util::make_vec<Guard>(Guard{Relation::equal, term_u})};
            }
            auto term_v = TermSymbol{loc, ctx_->store().num_ref(v)};
            return LitComparison{
                loc, Sign::none, term_var,
                Util::make_vec<Guard>(Guard{Relation::equal, TermBinary{loc, term_u, BinaryOperator::dots, term_v}})};
        };
        auto it = dom.begin();
        for (auto &state : states) {
            auto const &[var, interval] = *it++;
            if (!slv.strengthens(var)) {
                continue;
            }
            if (interval.has_value(IEInterval::Lower) && interval.has_value(IEInterval::Upper)) {
                if (!state.value(IEInterval::Lower) || !state.value(IEInterval::Upper)) {
                    res_lits.append(
                        make_interval(var, interval.value(IEInterval::Lower), interval.value(IEInterval::Upper)));
                }
            } else if (interval.has_value(IEInterval::Lower)) {
                if (!state.value(IEInterval::Lower)) {
                    res_lits.append(make_relation(var, Relation::greater_equal, interval.value(IEInterval::Lower)));
                }
            } else if (interval.has_value(IEInterval::Upper) && !state.value(IEInterval::Upper)) {
                res_lits.append(make_relation(var, Relation::less_equal, interval.value(IEInterval::Upper)));
            }
        }
        return res_lits;
    }

    //! Helper to compute bounds for a set of elements.
    template <class E, class R> auto compute_bounds_elem(E const &elem, R &elems) {
        auto sub_slv = IESolver{&slv_};
        elems.update(elem.rewrite(a_cond = compute_bounds(sub_slv, elem.loc(), elem.cond())));
    }

    // set aggregates and theory atoms

    template <bool Body> using HBRes = std::conditional_t<Body, std::optional<BdLit>, std::optional<HdLit>>;

    template <bool Body> auto operator()([[maybe_unused]] SetAggregate<Body> const &lit) -> HBRes<Body> {
        throw std::runtime_error("unpool must be called before computing bounds");
    }

    template <bool Body> auto operator()(TheoryAtom<Body> const &lit) -> HBRes<Body> {
        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            compute_bounds_elem(elem, res_elems);
        }
        return lit.rewrite(a_elems = std::move(res_elems));
    }

    // head literals

    auto operator()(HdLit const &lit) -> std::optional<HdLit> { return std::visit(*this, lit); }

    auto operator()([[maybe_unused]] HdLitSimple const &lit) -> std::optional<HdLit> { return std::nullopt; }

    auto operator()(HdLitDisjunction const &lit) -> std::optional<HdLit> {
        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            if (auto const *clit = std::get_if<CondLit>(&elem)) {
                compute_bounds_elem(*clit, res_elems);
            } else {
                res_elems.keep();
            }
        }
        return lit.rewrite(a_elems = std::move(res_elems));
    }

    auto operator()(HdLitAggregate const &lit) -> std::optional<HdLit> {
        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            compute_bounds_elem(elem, res_elems);
        }
        return lit.rewrite(a_elems = std::move(res_elems));
    }

    // body literals

    auto operator()(BdLit const &lit) -> std::optional<BdLit> { return std::visit(*this, lit); }

    auto operator()([[maybe_unused]] BdLitSimple const &lit) -> std::optional<BdLit> { return std::nullopt; }

    auto operator()(BdLitConjunction const &conj) -> std::optional<BdLit> {
        auto sub_slv = IESolver{&slv_};
        return conj.lit().rewrite(a_cond = compute_bounds(sub_slv, conj.lit().loc(), conj.lit().cond()));
    }

    auto operator()(BdLitAggregate const &lit) -> std::optional<BdLit> {
        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            compute_bounds_elem(elem, res_elems);
        }
        return lit.rewrite(a_elems = std::move(res_elems));
    }

    auto operator()(BdLitSort const &lit) -> std::optional<BdLit> {
        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            compute_bounds_elem(elem, res_elems);
        }
        return lit.rewrite(a_elems = std::move(res_elems));
    }

    // statements

    template <class T, class F> auto compute_bounds_body(T const &stm, F &&fun) -> std::optional<Stm> {
        auto res_body = compute_bounds(slv_, stm.loc(), stm.body());

        // refine bounds in nested contexts
        auto res_body_nested = Util::ResultVec{res_body.value()};
        for (auto const &lit : res_body.value()) {
            res_body_nested.update((*this)(lit));
        }
        if (res_body_nested.has_value()) {
            res_body.replace_all(std::move(res_body_nested).value());
        }

        return std::invoke(std::forward<F>(fun), std::move(res_body));
    }

    auto operator()(Stm const &stm) -> std::optional<Stm> { return std::visit(*this, stm); }

    auto operator()(StmRule const &stm) -> std::optional<Stm> {
        return compute_bounds_body(stm, [&](auto res_body) -> std::optional<Stm> {
            return stm.rewrite(a_head = (*this)(stm.head()), a_body = std::move(res_body));
        });
    }

    auto operator()([[maybe_unused]] StmOptimize const &stm) -> std::optional<Stm> {
        throw std::runtime_error("unpool must be called before computing bounds");
    }

    template <class T> auto operator()([[maybe_unused]] T const &stm) -> std::optional<Stm> {
        if constexpr (Util::is_among<T, StmWeakConstraint, StmShow, StmProject, StmExternal, StmEdge, StmHeuristic>) {
            return compute_bounds_body(
                stm, [&](auto res_body) -> std::optional<Stm> { return stm.rewrite(a_body = std::move(res_body)); });
        } else {
            static_assert(Util::is_among<T, StmTheory, StmProjectSig, StmDefined, StmShowNothing, StmShowSig, StmScript,
                                         StmInclude, StmProgram, StmConst, StmParts, StmComment>);
            return std::nullopt;
        }
    }

    //! Check whether the bounds of some set of literals are unsatisfiable.
    [[nodiscard]] auto unsatisfiable() const -> bool { return unsatisfiable_; }

  private:
    RewriteContext *ctx_;
    IESolver slv_;
    bool unsatisfiable_ = false;
};

} // namespace

[[nodiscard]] auto compute_bounds(RewriteContext &ctx, Stm const &stm) -> Util::ResultState<Stm> {
    auto cb = ComputeBounds{ctx};
    auto res = cb(stm);
    return {!cb.unsatisfiable(), std::move(res)};
}

} // namespace CppClingo::Input
