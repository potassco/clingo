#include "transform.hh"

#include <clingo/input/print.hh> // IWYU pragma: keep (output operators used in macros or templates)
#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/dependency.hh>

#include <clingo/util/graph.hh>
#include <clingo/util/ordered_set.hh>
#include <clingo/util/type_traits.hh>
#include <clingo/util/unordered_map.hh>

#include <algorithm>
#include <deque>
#include <functional>
#include <queue>

namespace CppClingo::Input {

namespace {

using Dependency = std::tuple<size_t, Term const *, bool>;

using DependencyMap = Util::unordered_map<Sig, std::vector<Dependency>>;
using ProvideVec = std::vector<Term const *>;

enum class DependencyType : uint8_t {
    positive = 1,
    negative = 2,
};
CLINGO_ENABLE_BITSET_ENUM(DependencyType);

auto safe_sig(Term const &term) -> std::tuple<String, size_t, bool> {
    return signature(term).value(); // NOLINT(bugprone-unchecked-optional-access)
}

//! Builder for the dependencies between statements.
class AddDepend {
  public:
    AddDepend(size_t idx, DependencyMap &map, bool &normal) : idx_{idx}, map_{&map}, normal_{&normal} {}

    void operator()(LitSymbolic const &lit, DependencyType type) const {
        auto const &term = lit.term();
        auto sig = safe_sig(term);
        if (intersects(type, DependencyType::positive) && lit.sign() == Sign::none) {
            map_->operator[](sig).emplace_back(idx_, &term, false);
        }
        if (intersects(type, DependencyType::negative) || lit.sign() != Sign::none) {
            map_->operator[](sig).emplace_back(idx_, &term, true);
        }
    }

    template <class T>
        requires Util::is_among<T, LitComparison, LitBool>
    void operator()([[maybe_unused]] T const &lit, [[maybe_unused]] DependencyType type) const {}

    void operator()(Lit const &lit, DependencyType type) const {
        std::visit([type, this](auto const &lit) { (*this)(lit, type); }, lit);
    }

    void operator()(LitArray const &lits, DependencyType type) const {
        for (auto const &lit : lits) {
            (*this)(lit, type);
        }
    }

    void operator()([[maybe_unused]] HdLitSimple const &lit) const {
        // Note: we can ignore the literal here because all negative literals
        // have been shifted to the body and positive literals do not induce a
        // dependency.
    }

    void operator()(HdLitDisjunction const &lit) const {
        *normal_ = false;
        for (auto const &elem : lit.elems()) {
            std::visit(
                [this]<class T>(T const &lit) {
                    if constexpr (Util::matches<T, CondLit>) {
                        (*this)(lit.cond(), DependencyType::positive);
                    }
                },
                elem);
        }
    }

    template <class T>
        requires Util::is_among<T, HdLitSetAggregate, HdLitAggregate, HdLitTheoryAtom>
    void operator()(T const &lit) const {
        *normal_ = false;
        for (auto const &elem : lit.elems()) {
            (*this)(elem.cond(), DependencyType::positive);
        }
    }

    void operator()(HdLit const &lit) const { std::visit(*this, lit); }

    void operator()(BdLitSimple const &lit) const { (*this)(lit.lit(), DependencyType::positive); }

    void operator()(BdLitConjunction const &lit) const {
        (*this)(lit.lit().lit(), DependencyType::positive);
        (*this)(lit.lit().cond(), DependencyType::positive | DependencyType::negative);
    }

    void operator()(BdLitSetAggregate const &lit) const {
        auto type = aggregate_type_(lit.sign(), reduct_is_monotone(lit.lhs(), AggregateFunction::count, lit.rhs()));
        for (auto const &elem : lit.elems()) {
            (*this)(elem.lit(), type);
            (*this)(elem.cond(), type);
        }
    }

    void operator()(BdLitAggregate const &lit) const {
        auto type = aggregate_type_(lit.sign(), reduct_is_monotone(lit.lhs(), lit.fun(), lit.rhs()));
        for (auto const &elem : lit.elems()) {
            (*this)(elem.cond(), type);
        }
    }

    void operator()(BdLitSort const &lit) const {
        for (auto const &elem : lit.elems()) {
            (*this)(elem.cond(), DependencyType::positive | DependencyType::negative);
        }
    }

    void operator()(BdLitTheoryAtom const &lit) const {
        *normal_ = false;
        for (auto const &elem : lit.elems()) {
            (*this)(elem.cond(), DependencyType::positive);
        }
    }

    void operator()(BdLit const &lit) const { std::visit(*this, lit); }

    template <class T>
        requires Util::is_among<T, StmTheory, StmOptimize, StmShowNothing, StmShowSig, StmProjectSig, StmDefined,
                                StmScript, StmInclude, StmProgram, StmConst, StmParts, StmComment>
    void operator()([[maybe_unused]] T const &stm) const {}

    template <class T>
        requires Util::is_among<T, StmRule, StmWeakConstraint, StmShow, StmProject, StmExternal, StmEdge, StmHeuristic>
    void operator()(T const &stm) const {
        if constexpr (Util::matches<T, StmRule>) {
            std::visit(*this, stm.head());
        }
        if constexpr (Util::matches<T, StmProject, StmHeuristic>) {
            auto sig = safe_sig(stm.atom());
            map_->operator[](sig).emplace_back(idx_, &stm.atom(), false);
        }
        std::for_each(stm.body().begin(), stm.body().end(), *this);
    }

  private:
    //! The type of the dependencies on the elements of an aggregate.
    //!
    //! Unlike simple literals, negated aggregates also induce positive
    //! dependencies: an aggregate is evaluated over the elements gathered so
    //! far, so all of them have to be grounded before the aggregate, which
    //! must not be split from the definitions of its element atoms.
    //!
    //! \note This is conservative. A negated aggregate could be split off if
    //! its elements were grounded together with the definitions of their
    //! atoms and the aggregate itself in a later component, once the domain
    //! of its elements is complete. This would distribute aggregates and their
    //! elements over multiple components. Revisit when investigating
    //! aggregates.
    static auto aggregate_type_(Sign sign, bool monotone) -> DependencyType {
        if (!monotone || sign != Sign::none) {
            return DependencyType::positive | DependencyType::negative;
        }
        return DependencyType::positive;
    }

    size_t idx_;
    DependencyMap *map_;
    bool *normal_;
};

class AddProvide {
  public:
    explicit AddProvide(ProvideVec &provide) : provide_{&provide} {}

    void operator()(LitSymbolic const &lit) const {
        // Note: could be made an assertion
        if (lit.sign() == Sign::none) {
            provide_->emplace_back(&lit.term());
        }
    }

    template <class T> void operator()(T const &lit) const {
        if constexpr (Util::is_among<T, HdLitSetAggregate, HdLitAggregate>) {
            for (auto const &elem : lit.elems()) {
                (*this)(elem.lit());
            }
        } else {
            static_assert(
                Util::is_among<T, LitComparison, LitBool, HdLitTheoryAtom, StmWeakConstraint, StmShow, StmProject,
                               StmEdge, StmHeuristic, StmTheory, StmOptimize, StmShowNothing, StmShowSig, StmProjectSig,
                               StmDefined, StmScript, StmInclude, StmProgram, StmConst, StmParts, StmComment>);
        }
    }

    void operator()(Lit const &lit) const { std::visit(*this, lit); }

    void operator()([[maybe_unused]] HdLitSimple const &lit) const { std::visit(*this, lit.lit()); }

    void operator()(HdLitDisjunction const &lit) const {
        for (auto const &elem : lit.elems()) {
            std::visit(
                [this]<class T>(T const &lit) {
                    if constexpr (Util::matches<T, CondLit>) {
                        std::visit(*this, lit.lit());
                    } else {
                        std::visit(*this, lit);
                    }
                },
                elem);
        }
    }

    void operator()(HdLit const &lit) const { std::visit(*this, lit); }

    void operator()(StmRule const &stm) const { std::visit(*this, stm.head()); }

    void operator()(StmExternal const &stm) const { provide_->emplace_back(&stm.atom()); }

  private:
    ProvideVec *provide_;
};

using Assignment = Util::unordered_map<String, Term const *>;

class Unifier {
  public:
    explicit Unifier(SymbolStore &store) : store_{&store} {}
    auto unify(Term const &a, Term const &b) -> bool {
        ass_.clear();
        projections_.clear();
        terms_.clear();
        return unify_(a, b);
    }

    template <class T, class U> auto unify_(T const &a, U const &b) = delete;

    template <class T, class U> auto match_(Symbol const &a, U const &b) = delete;

  private:
    //! Follow the bindings of variables.
    //!
    //! Bindings are acyclic because the occurs check also follows bindings.
    [[nodiscard]] auto deref_(Term const &term) const -> Term const & {
        auto const *res = &term;
        while (auto const *var = std::get_if<TermVariable>(res)) {
            auto it = ass_.find(var->name());
            if (it == ass_.end()) {
                break;
            }
            res = it->second;
        }
        return *res;
    }

    //! Get the variable standing for the given projection.
    //!
    //! Each projection is a fresh variable, which has to be the same when the
    //! projection is reached again via a binding. The names of the variables
    //! cannot clash with the names of other variables.
    auto projection_var_(Projection const &proj) -> Term const & {
        auto [it, ins] = projections_.try_emplace(&proj, nullptr);
        if (ins) {
            auto name = store_->string_ref("*" + std::to_string(projections_.size()));
            it.value() = &terms_.emplace_back(TermVariable{proj.loc(), name});
        }
        return *it->second;
    }

    //! Get the term of a tuple element using a fresh variable for projections.
    auto element_term_(Argument const &elem) -> Term const & {
        if (auto const *term = std::get_if<Term>(&elem); term != nullptr) {
            return *term;
        }
        return projection_var_(std::get<Projection>(elem));
    }

    auto occurs_check_(String name, ArgumentTuple const &tup) -> bool {
        return std::ranges::all_of(tup.elems(), [name, this](auto const &arg) {
            if (auto const *proj = std::get_if<Projection>(&arg); proj != nullptr && !projections_.contains(proj)) {
                return true;
            }
            return occurs_check_(name, element_term_(arg));
        });
    }

    auto occurs_check_(String name, Term const &b) -> bool {
        // Note: assumes that arithmetic operations are wrapped within tuples/functions
        return std::visit(
            [&, this]<class T>(T const &v_b) -> bool {
                if constexpr (Util::matches<T, TermVariable>) {
                    if (name == v_b.name()) {
                        return false;
                    }
                    auto it = ass_.find(v_b.name());
                    return it == ass_.end() || occurs_check_(name, *it->second);
                } else if constexpr (Util::matches<T, TermSymbol>) {
                    return true;
                } else if constexpr (Util::matches<T, TermTuple>) {
                    return std::ranges::all_of(v_b.pool(), [name, this](auto const &x) {
                        return std::visit([name, this](auto const &x) { return this->occurs_check_(name, x); }, x);
                    });
                } else if constexpr (Util::matches<T, TermFunction>) {
                    return std::ranges::all_of(v_b.pool(),
                                               [name, this](auto const &x) { return this->occurs_check_(name, x); });
                } else if constexpr (Util::matches<T, TermAbs>) {
                    return std::ranges::all_of(v_b.pool(),
                                               [name, this](auto const &x) { return this->occurs_check_(name, x); });
                } else if constexpr (Util::matches<T, TermUnary>) {
                    return occurs_check_(name, *v_b.rhs());
                } else if constexpr (Util::matches<T, TermFormatString>) {
                    return std::ranges::all_of(v_b.elems(), [name, this](auto const &elem) {
                        return std::visit(
                            [this, name]<class U>(U const &x) {
                                if constexpr (Util::matches<U, FormatFieldLiteral>) {
                                    return true;
                                } else {
                                    static_assert(Util::matches<U, FormatFieldExpression>);
                                    return this->occurs_check_(name, x.lhs());
                                }
                            },
                            elem);
                    });
                } else {
                    static_assert(Util::matches<T, TermBinary>);
                    return occurs_check_(name, *v_b.lhs()) && occurs_check_(name, *v_b.rhs());
                }
            },
            b);
    }

    auto match_(SymbolSpan a, ArgumentTuple const &b) -> bool {
        if (a.size() != b.elems().size()) {
            return false;
        }
        auto it = b.elems().begin();
        for (auto sym : a) {
            if (!std::visit(
                    [this, sym]<class T>(T const &c) {
                        if constexpr (Util::matches<T, Projection>) {
                            return true;
                        } else {
                            return match_(sym, c);
                        }
                    },
                    *it++)) {
                return false;
            }
        }
        return true;
    }

    auto match_(Symbol const &a, Term const &b) -> bool {
        return std::visit(
            [&, this]<class T>(T const &v_b) -> bool {
                if constexpr (Util::matches<T, TermVariable>) {
                    if (auto it = ass_.find(v_b.name()); it != ass_.end()) {
                        return match_(a, *it->second);
                    }
                    terms_.emplace_back(TermSymbol{v_b.loc(), a});
                    ass_.emplace(v_b.name(), &terms_.back());
                    return true;
                } else if constexpr (Util::matches<T, TermFormatString>) {
                    return a.type() == SymbolType::string;
                } else if constexpr (Util::matches<T, TermSymbol>) {
                    return a == v_b.value();
                } else if constexpr (Util::matches<T, TermTuple>) {
                    return a.type() == SymbolType::tuple && match_(a.args(), std::get<ArgumentTuple>(v_b.pool().at(0)));
                } else if constexpr (Util::matches<T, TermFunction>) {
                    return a.type() == SymbolType::function && a.name() == v_b.name() && !v_b.external() &&
                           !a.has_classical_sign() && match_(a.args(), v_b.pool().at(0));
                } else if constexpr (Util::matches<T, TermAbs>) {
                    return a.type() == SymbolType::number && a.num() >= 0;
                } else if constexpr (Util::matches<T, TermUnary>) {
                    if (v_b.op() == UnaryOperator::negate) {
                        return a.type() == SymbolType::number;
                    }
                    if (a.type() == SymbolType::number) {
                        return match_(store_->num_ref(-a.num()), v_b.rhs());
                    }
                    if (a.type() == SymbolType::function) {
                        return match_(*a.flip_classical_sign(), v_b.rhs());
                    }
                    return false;
                } else {
                    static_assert(Util::matches<T, TermBinary>);
                    if (a.type() != SymbolType::number) {
                        return false;
                    }
                    if (auto l_b = check_linear(v_b); l_b) {
                        auto c = a.num() - l_b->n();
                        return c % l_b->m() == 0 && match_(store_->num_ref(c / l_b->m()), l_b->term_x());
                    }
                    return true;
                }
            },
            b);
    }

    auto unify_(ArgumentTuple const &a, ArgumentTuple const &b) -> bool {
        if (a.elems().size() != b.elems().size()) {
            return false;
        }
        for (auto it = a.elems().begin(), jt = b.elems().begin(), ie = a.elems().end(); it != ie; ++it, ++jt) {
            if (!unify_(element_term_(*it), element_term_(*jt))) {
                return false;
            }
        }
        return true;
    }

    auto unify_(LinearTerm const &a, LinearTerm const &b) -> bool {
        // the left-hand side of m_b * y = m_a * x + n_a - n_b is divisible by
        // m_b and so is m_a * x
        auto n = a.n() - b.n();
        if (n % b.m() != 0) {
            return false;
        }
        // var = m_a / m_b * tx + (n_a - n_b) / m_b
        auto m = a.m() / b.m();
        n /= b.m();
        terms_.emplace_back(TermBinary{
            a.term_mxn().loc(),
            TermBinary{location(a.term_mx()), TermSymbol{location(a.term_m()), store_->num_ref(std::move(m))},
                       BinaryOperator::times, a.term_x()},
            BinaryOperator::plus, TermSymbol{location(a.term_n()), store_->num_ref(std::move(n))}});
        if (auto it = ass_.find(b.x()); it != ass_.end()) {
            return unify_(terms_.back(), *it->second);
        }
        // Note: a cyclic binding is not added because it might still have an
        // integer solution
        if (occurs_check_(b.x(), terms_.back())) {
            ass_.emplace(b.x(), &terms_.back());
        }
        return true;
    }

    //! Unify -rhs with the given function term.
    auto unify_negated_(Term const &rhs_ref, Term const &fun) -> bool {
        return std::visit(
            [&, this]<class T>(T const &rhs) -> bool {
                if constexpr (Util::matches<T, TermVariable>) {
                    if (!occurs_check_(rhs.name(), fun)) {
                        return false;
                    }
                    terms_.emplace_back(TermUnary{rhs.loc(), UnaryOperator::minus, fun});
                    ass_.emplace(rhs.name(), &terms_.back());
                    return true;
                } else if constexpr (Util::matches<T, TermUnary>) {
                    return rhs.op() == UnaryOperator::minus && unify_(*rhs.rhs(), fun);
                } else if constexpr (Util::matches<T, TermSymbol>) {
                    return rhs.value().type() == SymbolType::function &&
                           match_(*rhs.value().flip_classical_sign(), fun);
                } else {
                    // functions, tuples, strings, and numbers
                    return false;
                }
            },
            deref_(rhs_ref));
    }

    auto unify_(Term const &a_ref, Term const &b_ref) -> bool {
        auto const &a = deref_(a_ref);
        auto const &b = deref_(b_ref);
        return std::visit(
            [&, this]<class A, class B>(A const &v_a, B const &v_b) -> bool {
                // variables
                if constexpr (Util::matches<A, TermVariable> || Util::matches<B, TermVariable>) {
                    if constexpr (Util::matches<A, TermVariable>) {
                        if constexpr (Util::matches<B, TermAbs, TermFormatString>) {
                            return true;
                        } else if constexpr (Util::matches<B, TermUnary>) {
                            // Note: a unary minus might be a classical
                            // negation and is therefore not treated as linear
                            // term here. A cyclic binding is not added
                            // because it might still have an integer solution.
                            if (occurs_check_(v_a.name(), b)) {
                                ass_.emplace(v_a.name(), &b);
                            }
                            return true;
                        } else if constexpr (Util::matches<B, TermBinary>) {
                            terms_.emplace_back(TermBinary{
                                v_a.loc(),
                                TermBinary{
                                    v_a.loc(),
                                    TermSymbol{v_a.loc(), store_->num_ref(Number(1))},
                                    BinaryOperator::times,
                                    a,
                                },
                                BinaryOperator::plus,
                                TermSymbol{v_a.loc(), CppClingo::SymbolStore::num_ref(0)},
                            });
                            return unify_(terms_.back(), b);
                        } else {
                            if (a == b) {
                                return true;
                            }
                            if (!occurs_check_(v_a.name(), b)) {
                                return false;
                            }
                            ass_.emplace(v_a.name(), &b);
                            return true;
                        }
                    } else {
                        return unify_(b, a);
                    }
                }
                // symbols
                else if constexpr (Util::matches<A, TermSymbol> || Util::matches<B, TermSymbol>) {
                    if constexpr (Util::matches<A, TermSymbol>) {
                        return match_(v_a.value(), b);
                    } else {
                        return match_(v_b.value(), a);
                    }
                }
                // format strings
                else if constexpr (Util::matches<A, TermFormatString> || Util::matches<B, TermFormatString>) {
                    if constexpr (!Util::matches<A, TermFormatString>) {
                        return unify_(b, a);
                    } else {
                        // NOTE: can only match symbols/variables handled above
                        return Util::matches<B, TermFormatString>;
                    }
                }
                // tuples
                else if constexpr (Util::matches<A, TermTuple> || Util::matches<B, TermTuple>) {
                    if constexpr (Util::matches<A, TermTuple> && Util::matches<B, TermTuple>) {
                        assert(v_a.pool().size() == 1 && std::holds_alternative<ArgumentTuple>(v_a.pool().front()));
                        assert(v_b.pool().size() == 1 && std::holds_alternative<ArgumentTuple>(v_b.pool().front()));
                        return unify_(std::get<ArgumentTuple>(v_a.pool().at(0)),
                                      std::get<ArgumentTuple>(v_b.pool().at(0)));
                    }
                    return false;
                }
                // functions
                else if constexpr (Util::matches<A, TermFunction> || Util::matches<B, TermFunction>) {
                    if constexpr (Util::matches<A, TermFunction> && Util::matches<B, TermFunction>) {
                        assert(v_a.pool().size() == 1);
                        assert(v_b.pool().size() == 1);
                        if (v_a.name() != v_b.name()) {
                            return false;
                        }
                        return unify_(v_a.pool().at(0), v_b.pool().at(0));
                    }
                    // Note: a classically negated term can be a function,
                    // e.g., -X with X = -f(1) is f(1)
                    if constexpr (Util::matches<A, TermUnary>) {
                        return v_a.op() == UnaryOperator::minus && unify_negated_(*v_a.rhs(), b);
                    } else if constexpr (Util::matches<B, TermUnary>) {
                        return v_b.op() == UnaryOperator::minus && unify_negated_(*v_b.rhs(), a);
                    }
                    return false;
                }
                // absolute terms
                else if constexpr (Util::matches<A, TermAbs> || Util::matches<B, TermAbs>) {
                    if constexpr (!Util::matches<A, TermAbs>) {
                        return unify_(b, a);
                    } else {
                        return !never_numeric(b);
                    }
                }
                // linear terms
                else if constexpr (Util::matches<A, TermBinary> || Util::matches<B, TermBinary>) {
                    if constexpr (!Util::matches<A, TermBinary>) {
                        return unify_(b, a);
                    } else if constexpr (Util::matches<B, TermBinary>) {
                        // handle linear terms
                        if (auto l_a = check_linear(v_a), l_b = check_linear(v_b); l_a && l_b) {
                            if (auto it = ass_.find(l_a->x()); it != ass_.end() && never_numeric(deref_(*it->second))) {
                                return false;
                            }
                            if (l_a->x() == l_b->x()) {
                                auto n = (l_b->n() - l_a->n());
                                auto d = (l_a->m() - l_b->m());
                                if (d != 0 && n % d == 0) {
                                    terms_.emplace_back(
                                        TermSymbol{v_a.loc(), store_->num_ref(std::move(n) / std::move(d))});
                                    return unify_(l_a->term_x(), terms_.back());
                                }
                                return n == 0;
                            }
                            if (auto it = ass_.find(l_b->x()); it != ass_.end() && never_numeric(deref_(*it->second))) {
                                return false;
                            }
                            if (l_a->m() % l_b->m() == 0) {
                                return unify_(*l_a, *l_b);
                            }
                            if (l_b->m() % l_a->m() == 0) {
                                return unify_(*l_b, *l_a);
                            }
                        }
                        return true;
                    } else if constexpr (Util::matches<B, TermUnary>) {
                        if (auto l_a = check_linear(v_a); l_a && v_b.op() == UnaryOperator::minus) {
                            terms_.emplace_back(TermBinary{
                                l_a->term_mxn().loc(),
                                TermBinary{
                                    location(l_a->term_mx()),
                                    TermSymbol{location(l_a->term_m()), store_->num_ref(-l_a->m())},
                                    BinaryOperator::times,
                                    l_a->term_x(),
                                },
                                BinaryOperator::plus,
                                TermSymbol{location(l_a->term_n()), store_->num_ref(-l_a->n())},
                            });
                            // -a ~ --b
                            return unify_(terms_.back(), *v_b.rhs());
                        }
                        return !never_numeric(b);
                    } else {
                        static_assert(Util::matches<B, void>);
                    }
                }
                // unary terms
                else if constexpr (Util::matches<A, TermUnary> || Util::matches<B, TermUnary>) {
                    if constexpr (!Util::matches<A, TermUnary>) {
                        return unify_(b, a);
                    } else if constexpr (Util::matches<B, TermUnary>) {
                        if (v_a.op() == v_b.op()) {
                            return unify_(*v_a.rhs(), *v_b.rhs());
                        }
                        if (v_a.op() == UnaryOperator::negate) {
                            return !never_numeric(v_b.rhs());
                        }
                        return !never_numeric(v_a.rhs());
                    } else {
                        static_assert(Util::matches<B, void>);
                    }
                } else {
                    static_assert(Util::matches<B, void>);
                }
            },
            a, b);
    }

    Assignment ass_;
    // NOTE: projections are identified by address, while the default hash
    // compares pointees, which treats all projections as equal
    Util::unordered_map<Projection const *, Term const *, std::hash<Projection const *>, std::equal_to<>> projections_;
    std::deque<Term> terms_;
    SymbolStore *store_;
};

struct Edge {
    //! The statement index.
    size_t index;
    //! The body atom representation.
    Term const *bd;
    //! The head atom representation.
    Term const *hd;
    //! Whether the edge is negative.
    bool is_negative;

    Edge(size_t index, Term const *from, Term const *to, bool is_negative)
        : index(index), bd(from), hd(to), is_negative(is_negative) {}
};

struct Node {
    //! The list of incoming edges.
    std::vector<Edge> depend;
    //! The scc index of the node.
    size_t scc = std::numeric_limits<size_t>::max();
    //! The refined scc index of the node.
    size_t sub_scc = std::numeric_limits<size_t>::max();
    //! The running index in the refined scc.
    size_t idx = 0;
    //! Whether the head of the statement is derived normally.
    //!
    //! This is the case for normal rules but not for choices, disjunctions, etc.
    bool normal = true;
};

class VariableRenamer final : public Transformer {
  public:
    VariableRenamer(NameGen &gen, Util::unordered_map<String, String> &map) : gen_{&gen}, map_{&map} {}

  private:
    using Transformer::do_transform;

    [[nodiscard]] auto do_transform(TermVariable const &var) const -> std::optional<Term> override {
        auto [it, ins] = map_->try_emplace(var.name(), String{});
        if (ins) {
            it.value() = gen_->new_name();
        }
        return var.update(a_name = it.value());
    }

    NameGen *gen_;
    Util::unordered_map<String, String> *map_;
};

auto rename(SymbolStore &store, Term const &term) -> std::optional<Term> {
    auto gen = NameGen{store, {}, "#U"};
    auto map = Util::unordered_map<String, String>{};
    return VariableRenamer{gen, map}.transform(term);
}

auto build_nodes(SymbolStore &store, std::vector<Stm> const &stms) -> std::vector<Node> {
    auto map = DependencyMap{};
    auto nodes = std::vector<Node>{};
    nodes.reserve(stms.size());
    // add dependencies to the dependency map
    auto i = size_t{0};
    for (auto const &stm : stms) {
        nodes.emplace_back();
        std::visit(AddDepend{i++, map, nodes.back().normal}, stm);
    }
    // build the dependency graph
    auto provide = ProvideVec{};
    auto unifier = Unifier{store};
    i = 0;
    for (auto const &hd_stm : stms) {
        provide.clear();
        std::visit(AddProvide{provide}, hd_stm);
        for (auto const *hd_term : provide) {
            auto hd_term_r = rename(store, *hd_term);
            auto const *hd_term_u = hd_term_r ? &*hd_term_r : hd_term;
            auto hd_sig = safe_sig(*hd_term_u);
            if (auto it = map.find(hd_sig); it != map.end()) {
                for (auto const &[bd_idx, bd_term, bd_sign] : it->second) {
                    if (unifier.unify(*hd_term_u, *bd_term)) {
                        // bd_term is provided by statement i
                        // in principle one could also store
                        // that hd_term updates the index of bd_term
                        // this would avoid having to update later on
                        // depending on how indices are designed
                        // edges within components are sufficient
                        nodes[bd_idx].depend.emplace_back(i, bd_term, hd_term, bd_sign);
                    }
                }
            }
        }
        ++i;
    }
    return nodes;
}

template <class T> void encode_html(T const &stm, std::ostream &out) {
    auto oss = std::stringstream{};
    oss << stm;
    for (auto c : oss.str()) {
        switch (c) {
            case '&': {
                out << "&amp;";
                break;
            }
            case '\"': {
                out << "&quot;";
                break;
            }
            case '\'': {
                out << "&apos;";
                break;
            }
            case '<': {
                out << "&lt;";
                break;
            }
            case '>': {
                out << "&gt;";
                break;
            }
            default: {
                out << c;
                break;
            }
        }
    }
}

} // namespace

namespace {

//! The priority of a statement when ordering components.
//!
//! Components are grounded as early as possible in this order: integrity
//! constraints, which can stop grounding, then normal rules and all other
//! statements, whose facts simplify later heads, then disjunctions, and last
//! choices and head aggregates.
enum class StmPriority : uint8_t {
    constraint = 0,
    normal = 1,
    disjunction = 2,
    choice = 3,
};

auto stm_priority(Stm const &stm) -> StmPriority {
    auto const *rule = std::get_if<StmRule>(&stm);
    if (rule == nullptr) {
        return StmPriority::normal;
    }
    return std::visit(
        []<class T>(T const &hd) {
            if constexpr (Util::matches<T, HdLitSimple>) {
                auto const *lit = std::get_if<LitBool>(&hd.lit());
                auto is_false = lit != nullptr && (lit->sign() == Sign::once) == lit->value();
                return is_false ? StmPriority::constraint : StmPriority::normal;
            } else if constexpr (Util::matches<T, HdLitDisjunction>) {
                return StmPriority::disjunction;
            } else if constexpr (Util::matches<T, HdLitAggregate, HdLitSetAggregate>) {
                return StmPriority::choice;
            } else {
                return StmPriority::normal;
            }
        },
        rule->head());
}

//! Reorder the given components by priority.
//!
//! The components are given in a topological order of the dependency graph
//! with scc indices assigned to the nodes. Among the components whose
//! dependencies have been grounded, the one with the lowest priority is
//! chosen next, where the priority of a component is the highest priority of
//! its statements; ties keep the given order. The components themselves stay
//! unchanged.
void order_components(StmVec const &stms, std::vector<Node> const &nodes, Components &comps) {
    auto n = comps.size();
    auto prio = std::vector<StmPriority>(n, StmPriority::constraint);
    auto succ = std::vector<std::vector<size_t>>(n);
    auto in_degree = std::vector<size_t>(n, 0);
    for (size_t i = 0; i < nodes.size(); ++i) {
        auto scc = nodes[i].scc;
        prio[scc] = std::max(prio[scc], stm_priority(stms[i]));
        for (auto const &edge : nodes[i].depend) {
            if (auto dep = nodes[edge.index].scc; dep != scc) {
                assert(dep < scc);
                succ[dep].emplace_back(scc);
            }
        }
    }
    for (auto &out : succ) {
        std::ranges::sort(out);
        auto [it, ie] = std::ranges::unique(out);
        out.erase(it, ie);
        for (auto scc : out) {
            ++in_degree[scc];
        }
    }
    using Item = std::pair<StmPriority, size_t>;
    auto queue = std::priority_queue<Item, std::vector<Item>, std::greater<>>{};
    for (size_t scc = 0; scc < n; ++scc) {
        if (in_degree[scc] == 0) {
            queue.emplace(prio[scc], scc);
        }
    }
    auto sorted = Components{};
    sorted.reserve(n);
    while (!queue.empty()) {
        auto scc = queue.top().second;
        queue.pop();
        sorted.emplace_back(std::move(comps[scc]));
        for (auto next : succ[scc]) {
            if (--in_degree[next] == 0) {
                queue.emplace(prio[next], next);
            }
        }
    }
    assert(sorted.size() == n);
    comps = std::move(sorted);
}

} // namespace

auto analyze(SymbolStore &store, StmVec const &stms, std::vector<Stm const *> *srcs) -> Components {
    assert(srcs == nullptr || stms.size() == srcs->size());
    auto nodes = build_nodes(store, stms);
    // build graph considering positive and negative dependencies
    auto graph = Util::Graph{};
    graph.ensure_size(nodes.size());
    auto i = size_t{0};
    for (auto const &node : nodes) {
        for (auto [j, _bd_term, _hd_term, sign] : node.depend) {
            graph.add_edge(i, j);
        }
        ++i;
    }
    auto comps = Components{};
    graph.tarjan([&, num_scc = size_t{0}](auto const &scc) mutable {
        comps.emplace_back();
        auto &sub_comps = comps.back();
        // tag sccs
        auto n = size_t{0};
        for (auto i : scc) {
            nodes[i].scc = num_scc;
            nodes[i].idx = n;
            ++n;
        }
        // build graph considering only positive dependencies
        auto sub_graph = Util::Graph{};
        sub_graph.ensure_size(n);
        for (auto i : scc) {
            for (auto const &[j, _bd_term, _hd_term, sign] : nodes[i].depend) {
                if (!sign && nodes[j].scc == num_scc) {
                    sub_graph.add_edge(nodes[i].idx, nodes[j].idx);
                }
            }
        }
        sub_graph.tarjan([&, num_sub_scc = size_t{0}](auto const &sub_scc) mutable {
            auto comp = Component{};
            comp.stms.reserve(sub_scc.size());
            if (srcs != nullptr) {
                comp.srcs.reserve(sub_scc.size());
            }
            for (auto i : sub_scc) {
                nodes[scc[i]].sub_scc = num_sub_scc;
            }
            for (auto i : sub_scc) {
                auto const &stm = stms[scc[i]];
                if (!nodes[scc[i]].normal) {
                    comp.type -= ComponentType::positive;
                }
                comp.stms.emplace_back(&stm);
                if (srcs != nullptr) {
                    comp.srcs.emplace_back((*srcs)[scc[i]]);
                }
                for (auto const &[idx, bd_term, hd_term, sign] : nodes[scc[i]].depend) {
                    auto const &node = nodes[idx];
                    comp.depend.emplace(safe_sig(*bd_term));
                    if (std::tie(node.scc, node.sub_scc) >= std::tie(num_scc, num_sub_scc)) {
                        if (sign) {
                            comp.type -= ComponentType::positive;
                        } else {
                            comp.type -= ComponentType::single_pass;
                        }
                        auto &hd_terms = comp.incomplete[bd_term];
                        if (node.sub_scc == num_sub_scc) {
                            hd_terms.emplace(hd_term);
                        }
                    }
                }
            }
            sub_comps.emplace_back(std::move(comp));
            ++num_sub_scc;
        });
        ++num_scc;
    });
    order_components(stms, nodes, comps);
    return comps;
}

Providers::Providers(SymbolStore &store, std::vector<Stm> const &stms) : store_{&store} {
    auto provide = ProvideVec{};
    for (auto const &stm : stms) {
        provide.clear();
        std::visit(AddProvide{provide}, stm);
        for (auto const *term : provide) {
            // NOTE: variables are renamed apart from the variables of body literals
            auto renamed = rename(store, *term);
            auto const &head = renamed ? *renamed : *term;
            heads_[safe_sig(head)].emplace_back(head);
        }
    }
}

auto Providers::provides(Term const &term) const -> bool {
    auto sig = signature(term);
    if (!sig) {
        return true;
    }
    auto it = heads_.find(*sig);
    if (it == heads_.end()) {
        return false;
    }
    auto unifier = Unifier{*store_};
    return std::ranges::any_of(it->second, [&](Term const &head) { return unifier.unify(head, term); });
}

auto unify(SymbolStore &store, Term const &a, Term const &b) -> bool {
    return Unifier{store}.unify(a, b);
}

void visualize(Components const &comps, std::ostream &out) {
    out << "digraph {\n";
    auto i = size_t{0};
    for (auto const &sub_comps : comps) {
        out << "  subgraph cluster_" << i << " {\n";
        out << "    label = \"component " << i << "\";\n";
        auto j = size_t{0};
        for (auto const &comp : sub_comps) {
            out << "    subgraph cluster_" << i << "_" << j << " {\n";
            out << "      label = \"subcomponent " << j << "\";\n";
            out << "      stms_" << i << "_" << j << " [label=<";
            out << "statements[" << (intersects(comp.type, ComponentType::positive) ? "positive" : "negative") << ", "
                << (intersects(comp.type, ComponentType::single_pass) ? "single-pass" : "multi-pass") << "]:";
            for (auto const &stm : comp.stms) {
                out << "<br/>";
                encode_html(*stm, out);
            }
            if (!comp.incomplete.empty()) {
                out << "<br/>incomplete:";
                bool comma = false;
                Util::ordered_set<std::reference_wrapper<Term const>> incomplete;
                for (auto const &[bd, hd] : comp.incomplete) {
                    if (incomplete.emplace(*bd).second) {
                        if (comma) {
                            out << ",";
                        } else {
                            comma = true;
                        }
                        out << " ";
                        encode_html(*bd, out);
                    }
                }
            }
            out << ">];\n";
            out << "    }\n";
            ++j;
        }
        out << "  }\n";
        ++i;
    }
    if (!comps.empty()) {
        bool comma = false;
        out << "  ";
        for (auto i = size_t{0}; i < comps.size(); ++i) {
            for (auto j = size_t{0}; j < comps[i].size(); ++j) {
                if (comma) {
                    out << " -> ";
                } else {
                    comma = true;
                }
                out << "stms_" << i << "_" << j;
            }
        }
        out << " [style=\"invis\"];\n";
    }
    out << "}\n";
}

namespace {

class AnalyzeVisitor {
  public:
    AnalyzeVisitor(SharedSigSet &provide, Util::ordered_map<SharedSig, Location> &depend)
        : provide_{&provide}, depend_{&depend} {}

    // simple literals
    void visit([[maybe_unused]] LitBool const &lit, [[maybe_unused]] bool head) {}
    void visit([[maybe_unused]] LitComparison const &lit, [[maybe_unused]] bool head) {}
    void visit(LitSymbolic const &lit, bool head) { add_(lit.term(), head && lit.sign() == Sign::none); }

    // elements
    void visit(CondLit const &lit, bool head) {
        visit(lit.lit(), head);
        visit(lit.cond(), false);
    }
    void visit(SetAggregateElement const &elem, bool head) {
        visit(elem.lit(), head);
        visit(elem.cond(), false);
    }
    void visit(HdLitAggregateElement const &elem) {
        visit(elem.lit(), true);
        visit(elem.cond(), false);
    }
    void visit(TheoryElement const &elem) { visit(elem.cond(), false); }
    void visit(BdLitAggregateElement const &elem) { visit(elem.cond(), false); }
    void visit(OptimizeElement const &elem) { visit(elem.cond(), false); }

    // head literals
    void visit(HdLitSimple const &hd_lit) { visit(hd_lit.lit(), true); }
    void visit(HdLitDisjunction const &hd_lit) { visit(hd_lit.elems(), true); }
    void visit(HdLitAggregate const &hd_lit) { visit(hd_lit.elems()); }
    void visit(HdLitSetAggregate const &hd_lit) { visit(hd_lit.elems(), true); }
    void visit(HdLitTheoryAtom const &hd_lit) { visit(hd_lit.elems()); }

    // body literals
    void visit(BdLitSimple const &bd_lit) { visit(bd_lit.lit(), false); }
    void visit(BdLitConjunction const &bd_lit) { visit(bd_lit.lit(), false); }
    void visit(BdLitAggregate const &bd_lit) { visit(bd_lit.elems()); }
    void visit(BdLitSort const &bd_lit) { visit(bd_lit.elems()); }
    void visit(BdLitSetAggregate const &bd_lit) { visit(bd_lit.elems(), false); }
    void visit(BdLitTheoryAtom const &bd_lit) { visit(bd_lit.elems()); }

    // statements
    void visit(StmRule const &stm) {
        visit(stm.head());
        visit(stm.body());
    }
    void visit([[maybe_unused]] StmTheory const &stm) {}
    void visit(StmOptimize const &stm) { visit(stm.elems()); }
    void visit(StmWeakConstraint const &stm) { visit(stm.body()); }
    void visit(StmShow const &stm) { visit(stm.body()); }
    void visit([[maybe_unused]] StmShowNothing const &stm) {}
    void visit(StmShowSig const &stm) {
        depend_->emplace(SharedSig{stm.name(), stm.arity(), stm.sign()}, location(stm));
    }
    void visit(StmProject const &stm) {
        add_(stm.atom(), false);
        visit(stm.body());
    }
    void visit(StmProjectSig const &stm) {
        depend_->emplace(SharedSig{stm.name(), stm.arity(), stm.sign()}, location(stm));
    }
    void visit(StmDefined const &stm) { provide_->emplace(stm.name(), stm.arity(), stm.sign()); }
    void visit(StmExternal const &stm) {
        add_(stm.atom(), true);
        visit(stm.body());
    }
    void visit(StmEdge const &stm) { visit(stm.body()); }
    void visit(StmHeuristic const &stm) {
        add_(stm.atom(), false);
        visit(stm.body());
    }
    void visit([[maybe_unused]] StmScript const &stm) {}
    void visit([[maybe_unused]] StmInclude const &stm) {}
    void visit([[maybe_unused]] StmProgram const &stm) {}
    void visit([[maybe_unused]] StmConst const &stm) {}
    void visit([[maybe_unused]] StmParts const &stm) {}
    void visit([[maybe_unused]] StmComment const &stm) {}

    template <class... T, class... A> void visit(std::variant<T...> const &expr, A... args) {
        std::visit(*this, expr, std::variant<A>(args)...);
    }

    template <class T, class... A> void visit(Util::immutable_array<T> const &expr, A... args) {
        for (auto const &elem : expr) {
            visit(elem, args...);
        }
    }

    template <class E, class... A> void operator()(E const &expr, A... args) { return visit(expr, args...); }

  private:
    void add_(Term const &atom, bool head) const {
        if (auto osig = signature(atom)) {
            if (head) {
                provide_->emplace(get<0>(*osig), get<1>(*osig), get<2>(*osig));
            } else {
                depend_->try_emplace(SharedSig{get<0>(*osig), get<1>(*osig), get<2>(*osig)}, location(atom));
            }
        }
    }

    SharedSigSet *provide_;
    Util::ordered_map<SharedSig, Location> *depend_;
};

} // namespace

void analyze(Stm const &stm, SharedSigSet &provide, Util::ordered_map<SharedSig, Location> &depend) {
    AnalyzeVisitor{provide, depend}.visit(stm);
}

} // namespace CppClingo::Input
