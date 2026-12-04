#pragma once

#include <clingo/core/core.hh>
#include <clingo/core/location.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/ground/base.hh>
#include <clingo/ground/instantiator.hh>
#include <clingo/ground/script.hh>
#include <clingo/ground/term.hh>

#include <clingo/util/ordered_map.hh>

#include <algorithm>
#include <functional>
#include <memory_resource>
#include <utility>

namespace CppClingo::Ground {

//! @addtogroup ground_literal
//! @{

//! Available variable selection modes.
enum class VarSelectMode : uint8_t {
    depend = 1,  //!< Get variables a literal depends on.
    provide = 2, //!< Get variables provided by a literal.
    all = 3,     //!< Get all variables in a literal.
};

class Lit;
//! A unique pointer holding a literal.
using ULit = std::unique_ptr<Lit>;
//! A vector of literals.
using ULitVec = std::vector<ULit>;

//! The base class for groundable literals.
class Lit {
  public:
    //! Destroy the literal.
    virtual ~Lit() = default;

    //! Get the variables in the predicate.
    void vars(VariableSet &vars, VarSelectMode mode) const { do_vars(vars, mode); }

    //! Returns true if matching literals are always fact.
    //!
    //! For example, symbolic literals are domain if there are no negative
    //! cycles through them and their (current) base is domain.
    [[nodiscard]] auto domain() const -> bool { return do_domain(); }
    //! Returns true if the literal can be grounded in a single pass.
    //!
    //! Such literals are always have a complete state ready to be output.
    [[nodiscard]] auto single_pass() const -> bool { return do_single_pass(); }
    //! Returns true if the base of the literal is complete at the time of grounding.
    [[nodiscard]] auto matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                               std::vector<bool> const &bound) -> std::pair<UMatcher, std::optional<size_t>> {
        return do_matcher(mbr, type, bound);
    }
    //! Compute a score used to order rule bodies.
    //!
    //! A not-yet-grounded recursive domain reads as size 0 at linearization;
    //! `estimate` is the size to score such a literal at instead. Literals
    //! without such a domain ignore it.
    [[nodiscard]] auto score(std::vector<bool> const &bound, double estimate) const -> double {
        return do_score(bound, estimate);
    }
    //! The size of the literal's domain.
    //!
    //! This function only returns a value that matche the given selector and
    //! that have know sizes.
    [[nodiscard]] auto domain_size(EstimateSelector sel) const -> std::optional<double> { return do_domain_size(sel); }

    //! Output the literal.
    //!
    //! If the literal is a fact, it should not be output and the function
    //! should return false.
    [[nodiscard]] auto output(EvalContext const &ctx, OutputLit &out) const -> bool { return do_output(ctx, out); }

    //! Copy the literal.
    [[nodiscard]] auto copy() const -> ULit { return do_copy(); }

    //! Compute a hash for the literal.
    [[nodiscard]] auto hash() const -> size_t { return do_hash(); }

    //! Compare two literals.
    friend auto operator==(Lit const &a, Lit const &b) -> bool { return a.do_equal_to(b); }
    //! Compare two literals.
    friend auto operator<=>(Lit const &a, Lit const &b) -> std::weak_ordering { return a.do_compare_to(b); }
    //! Print the literal.
    friend auto operator<<(std::ostream &out, Lit const &lit) -> std::ostream & {
        lit.do_print(out);
        return out;
    }

  private:
    virtual void do_vars(VariableSet &vars, VarSelectMode mode) const = 0;
    [[nodiscard]] virtual auto do_domain() const -> bool = 0;
    [[nodiscard]] virtual auto do_single_pass() const -> bool { return false; }
    [[nodiscard]] virtual auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                          std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> = 0;
    [[nodiscard]] virtual auto do_score(std::vector<bool> const &bound, double estimate) const -> double = 0;
    [[nodiscard]] virtual auto do_domain_size(EstimateSelector sel) const -> std::optional<double> = 0;
    virtual void do_print(std::ostream &out) const = 0;
    virtual auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool = 0;
    [[nodiscard]] virtual auto do_copy() const -> ULit = 0;
    [[nodiscard]] virtual auto do_hash() const -> size_t = 0;
    [[nodiscard]] virtual auto do_equal_to(Lit const &other) const -> bool = 0;
    [[nodiscard]] virtual auto do_compare_to(Lit const &other) const -> std::weak_ordering = 0;
};

//! A literal representing a comparison.
class LitComparison : public Lit {
  public:
    //! Construct the literal.
    LitComparison(UTerm lhs, Relation cmp, UTerm rhs) : lhs_{std::move(lhs)}, rhs_{std::move(rhs)}, cmp_{cmp} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;

    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    UTerm lhs_;
    UTerm rhs_;
    Relation cmp_;
};

//! A literal assigning the results of an external function call.
class LitExternal : public Lit {
  public:
    //! Construct the literal.
    LitExternal(ScriptCallback &ctx, Location loc, String name, UTerm lhs, UTermVec args)
        : ctx_{&ctx}, loc_{loc}, name_{name}, lhs_{std::move(lhs)}, args_{std::move(args)} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;

    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    //! Check if the function is callable reporting it once if not.
    [[nodiscard]] auto callable_(EvalContext const &ctx) -> bool;

    ScriptCallback *ctx_;
    Location loc_;
    String name_;
    UTerm lhs_;
    UTermVec args_;
    std::optional<bool> callable_cache_;
    bool logged_ = false;
};

//! A literal representing an interval assignment.
class LitInterval : public Lit {
  public:
    //! Construct the literal.
    //!
    //! The locations of the bounds are used to report bounds that are not
    //! numbers.
    LitInterval(UTerm lhs, UTerm lower, UTerm upper, Location loc_lower, Location loc_upper)
        : lhs_{std::move(lhs)}, lower_{std::move(lower)}, upper_{std::move(upper)}, loc_lower_{loc_lower},
          loc_upper_{loc_upper} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;

    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    UTerm lhs_;
    UTerm lower_;
    UTerm upper_;
    Location loc_lower_;
    Location loc_upper_;
    bool logged_ = false;
};

//! Marker for stratified literals.
constexpr auto stratified_index = std::numeric_limits<size_t>::max();

//! A symbolic literal.
class LitSymbolic : public Lit {
  public:
    //! Construct the literal.
    LitSymbolic(AtomBase &base, Sign sign, UTerm atom, size_t index, bool domain)
        : base_{&base}, atom_{std::move(atom)}, index_{index}, sign_{sign}, domain_{domain} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, double estimate) const -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;

    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    AtomBase *base_;
    UTerm atom_;
    //! The index of the literal.
    //!
    //! Note that only recursive literals have indices.
    size_t index_;
    size_t offset_ = 0;
    Symbol symbol_;
    //! Whether symbol_ has not been constructed because it did not exist when matching.
    bool pending_ = false;
    Sign sign_;
    //! Whether the literal occurs in a domain component.
    bool domain_;
};

//! Represents a simple head literal which is either represented by a symbol
//! term or `#false` captured by std::nullopt.
using AtomSimple = std::optional<std::tuple<Ground::UTerm, AtomBase &, std::vector<size_t>>>;

//! A literal similar to a symbolic literal.
//!
//! This literal takes care of projection during matching.
class LitProject : public Lit {
  public:
    //! Construct the literal.
    LitProject(ProjectState &state, Sign sign, UTerm atom, UTerm p_atom, size_t index, bool domain)
        : state_{&state}, atom_{std::move(atom)}, p_atom_{std::move(p_atom)}, index_{index}, sign_{sign},
          domain_{domain} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, double estimate) const -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;
    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    ProjectState *state_;
    UTerm atom_;
    UTerm p_atom_;
    size_t index_;
    size_t offset_ = 0;
    Symbol symbol_;
    //! Whether symbol_ has not been constructed because it did not exist when matching.
    bool pending_ = false;
    Sign sign_;
    bool domain_;
};

//! An auxiliary literal binding variables to the given symbols upon first match.
class LitTuple : public Lit {
  public:
    //! Construct the literal.
    LitTuple(VariableVec vars, SymbolVec &syms) : vars_{std::move(vars)}, syms_{&syms} {
        assert(vars_.size() == syms_->size());
    }

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;
    void do_print(std::ostream &out) const override;
    auto do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool override;
    [[nodiscard]] auto do_copy() const -> ULit override;
    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    VariableVec vars_;
    SymbolVec *syms_;
};

//! A literal ensuring that a list of terms evaluates.
class LitCheck : public Lit {
  private:
    [[nodiscard]] virtual auto do_check(EvalContext const &ctx) -> bool = 0;

    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;

    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;
};

//! A literal representing a Boolean.
class LitBool : public LitCheck {
  public:
    //! Construct the literal.
    explicit LitBool(bool value) : value_{value} {}

  private:
    [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override;
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_copy() const -> ULit override;

    bool value_;
};

//! Simple literal that discards whenever it matches to a fact.
//!
//! It is meant to prune rules whose heads have already been derived as facts.
class LitFactCheck : public LitCheck {
  public:
    //! Construct the literal.
    LitFactCheck(AtomBase &base, Term const &atom, Symbol &target) : base_{&base}, atom_{&atom}, target_{&target} {}

  private:
    [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override;
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_copy() const -> ULit override;

    AtomBase *base_;
    Term const *atom_;
    Symbol *target_;
};

//! A literal ensuring that a list of terms evaluates.
class LitFailCheck : public LitCheck {
  public:
    //! Construct the literal.
    //!
    //! Additionally, the first num terms are required to be numbers.
    //! The result of the evaluation is stored in the optional result vector.
    explicit LitFailCheck(UTermVec terms) : terms_{std::move(terms)} {}

  private:
    [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override;
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_copy() const -> ULit override;

    UTermVec terms_;
};

//! A vector of signatures, bases, and indices.
//!
//! Whenever a base has an update, its indices have to be propagated. The base
//! is identified by the signature and the vector sorted by this signature.
using BaseVec = std::vector<std::tuple<std::tuple<String, size_t, bool>, AtomBase *, std::vector<size_t>>>;

//! Sort the bases by signature and merge entries with the same signature.
//!
//! The indices of merged entries are combined because each of them has to be
//! updated when the base changes.
inline void merge_bases(BaseVec &bases) {
    std::ranges::sort(bases, std::less<>{}, [](auto const &x) -> decltype(auto) { return std::get<0>(x); });
    if (auto it = bases.begin(), jt = it, last = bases.end(); it != last) {
        while (++it != last) {
            auto &[it_sig, it_base, it_indices] = *it;
            auto &[jt_sig, jt_base, jt_indices] = *jt;
            if (jt_sig == it_sig) {
                jt_indices.insert(jt_indices.end(), it_indices.begin(), it_indices.end());
            } else if (++jt != it) {
                *jt = std::move(*it);
            }
        }
        bases.erase(++jt, last);
    }
    for (auto &[sig, base, indices] : bases) {
        std::ranges::sort(indices);
        indices.erase(std::ranges::unique(indices).begin(), indices.end());
    }
}

//! An aggregate literal without conditions.
class LitSimpleAggr : public Lit {
  public:
    //! Construct the literal.
    LitSimpleAggr(UTerm lhs, Relation cmp, AggregateFunction fun, std::vector<UTermVec> tuples)
        : lhs_{std::move(lhs)}, tuples_{std::move(tuples)}, fun_{fun}, cmp_{cmp} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    [[nodiscard]] auto do_domain() const -> bool override;
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size(EstimateSelector sel) const -> std::optional<double> override;

    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_compare_to(Lit const &other) const -> std::weak_ordering override;

    UTerm lhs_;
    std::vector<UTermVec> tuples_;
    AggregateFunction fun_;
    Relation cmp_;
};

//! @}

} // namespace CppClingo::Ground
