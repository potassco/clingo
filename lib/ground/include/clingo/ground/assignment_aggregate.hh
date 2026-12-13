#pragma once

#include <clingo/ground/aggregate.hh>
#include <clingo/ground/base.hh>
#include <clingo/ground/instantiator.hh>
#include <clingo/ground/literal.hh>
#include <clingo/ground/matcher.hh>
#include <clingo/ground/profile.hh>
#include <clingo/ground/statement.hh>
#include <clingo/ground/term.hh>

#include <clingo/core/core.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/number.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/hash.hh>
#include <clingo/util/ordered_map.hh>
#include <clingo/util/small_vector.hh>

#include <memory_resource>

namespace CppClingo::Ground {

//! @addtogroup ground_assignaggr
//!
//! An assignment aggregate `X = F { T : C; ... }` is a body aggregate whose
//! guard has variables that the rest of the rule body does not bind. Instead
//! of comparing the aggregate value with the guard, all values the aggregate
//! can take are computed and the guard is matched against each of them. The
//! global variables are the variables of the elements that also occur in the
//! rest of the rule body; an aggregate is grounded once per assignment of
//! them, and in the code, it is called an atom. AtomAssignAggr accumulates
//! the tuples of an atom and enumerates its possible values, where fact
//! tuples count for sure and the others might count or not.
//!
//! Control::build_bd_lit (lib/control/src/aggregate.cc) decides how a literal
//! is grounded. It is single-pass if no condition depends positively on the
//! component of the rule.
//!
//! **Single-pass aggregates.** The rule body contains a LitAssignAggrStrat.
//! When the global variables are bound, it grounds the conditions of its
//! elements (ElemAssignAggrStrat) with nested Instantiators, and
//! StateAssignAggrStrat derives the values of the current atom
//! (AtomAssignAggrStrat). An atom with exactly one value, for example
//! because all its tuples are facts, makes this value a fact. Otherwise, each
//! value is defined in the output the first time a rule instance outputs it.
//!
//! **Multi-pass aggregates.** Otherwise, like multi-pass body aggregates,
//! helper statements (StmAssignAggrElem) add the tuples of the elements and
//! the neutral element of the empty aggregate to a StateAssignAggr. After
//! each priority level, StateAssignAggr::propagate accumulates the new
//! tuples of the enqueued atoms and adds the pairs of atoms and new values
//! to the base matched by LitAssignAggr. The atoms are output by
//! StateAssignAggr::output as body aggregates with an equality guard.
//!
//! **Example.** In the program
//!
//! @code{.unparsed}
//! d(1..3). q(1,1). q(2,2). q(2,3). q(3,1). { q(3,2) }.
//! s(X,S) :- d(X), S = #sum+ { Y : q(X,Y) }.
//! @endcode
//!
//! X is global and the condition is single-pass. For X=1 and X=2, all tuples
//! are facts, so the atoms have the single values 1 and 5, and s(1,1) and
//! s(2,5) are facts. For X=3, the tuple 2 depends on the choice, so the atom
//! has the values 1 and 3:
//!
//! @code{.unparsed}
//! s(3,1) :- #sum+ { 1; 2: q(3,2) } = 1.
//! s(3,3) :- #sum+ { 1; 2: q(3,2) } = 3.
//! @endcode
//!
//! Adding the rule `q(1,2) :- s(3,3).` makes the aggregate multi-pass. Then
//! values are never facts because later tuples might change them, so s(2,5)
//! is output as `s(2,5) :- #sum+ { 2; 3 } = 5.`, and the later tuple 2 adds
//! the value 3 for X=1, output like the values for X=3.
//!
//! @{

//! Extensible ground representation of assignment aggregates.
class AtomAssignAggr {
  public:
    //! The possible values an assignment aggregate can take.
    //!
    //! Aggregates operating on numbers do not use symbols to avoid storing
    //! unnecessary intermediate symbols.
    using Values = std::variant<Util::small_vector<Number>, Util::small_vector<Symbol>>;

    //! Initialize for the given aggregate function.
    explicit AtomAssignAggr(AggregateFunction fun) : values_{init_(fun)} {}

    //! Accumulate a tuple.
    void accumulate(AggregateFunction fun, SymbolSpan tup, bool fact);

    //! Get the values to propagate.
    [[nodiscard]] auto todo_values() -> std::variant<NumberSpan, SymbolSpan>;

    //! Add a new element.
    void add_elem(size_t idx);
    //! Get the aggregate elements.
    [[nodiscard]] auto elems() const -> std::span<size_t const>;
    //! Enqueue aggregate to propagate its elements.
    [[nodiscard]] auto enqueue() -> bool;
    //! Dequeue an aggregate whose elements have been propagated.
    void dequeue();
    //! Get the elements that have to be propagated.
    [[nodiscard]] auto todo() -> std::span<size_t const>;

    //! Mark the accumulated values.
    void mark(SymbolCollector &gc) const {
        if (auto const *values = std::get_if<1>(&values_); values != nullptr) {
            mark_symbols(gc, *values);
        }
    }

  private:
    static auto init_(AggregateFunction fun) -> Values;

    [[nodiscard]] auto num_values_() const -> size_t;

    std::vector<size_t> elems_;
    Values values_;
    size_t propagated_vals_ = 0;
    size_t propagated_ = 0;
    bool enqueued_ = false;
};

//! The base capturing derived assignment aggregate atoms.
class BaseAssignAggr : public BaseImpl<std::pair<size_t, Symbol>, BaseAssignAggr> {
  public:
    using BaseImpl::contains;
    using BaseImpl::Key;
    //! Map containing the atoms.
    using AtomMap = Util::ordered_map<Symbol const *, AtomAssignAggr, Util::array_hash, Util::array_equal_to>;
    //! Map containing the derived atoms and their values.
    using AtomSet = Util::ordered_map<Key, size_t>;

    //! Construct an empty base.
    explicit BaseAssignAggr(size_t size) : atoms_{0, Util::array_hash{size}, Util::array_equal_to{size}} {}

    //! Add an atom to the base.
    //!
    //! This function should be called during propagation if an aggregate can match.
    auto add(size_t idx, Symbol val) -> bool;

    //! Get the number of derived atoms.
    [[nodiscard]] auto size() const -> size_t;

    //! Get the atom index of the given symbol.
    //!
    //! Note that only derived atoms have indices.
    [[nodiscard]] auto index(Key sym) const -> size_t;
    //! Get the i-th atom in the base.
    [[nodiscard]] auto nth(size_t i) const -> AtomSet::const_iterator;
    //! Get the i-th atom in the base.
    auto nth(size_t i) -> AtomSet::iterator;

    //! Get the underlying atoms.
    [[nodiscard]] auto atoms() -> AtomMap &;
    //! Get the underlying atom map.
    [[nodiscard]] auto atoms() const -> AtomMap const & { return atoms_; }
    //! Get the derived atoms.
    [[nodiscard]] auto derived() -> AtomSet &;
    //! Get the derived atoms.
    [[nodiscard]] auto derived() const -> AtomSet const & { return derived_; }

  private:
    AtomMap atoms_;
    AtomSet derived_;
};

class StmAssignAggrElem;

//! Helper class to construct symbol arrays identifying assignment and sort
//! aggregate atoms.
//!
//! The array holds the values of the global variables. Its size is not
//! stored here.
class AtomKeyAssignAggr {
  private:
    struct priv_tag {};

  public:
    //! Construct the key.
    AtomKeyAssignAggr(priv_tag tag, Assignment const &ass, VariableVec const &global);
    //! Prevent copying and moving.
    AtomKeyAssignAggr(AtomKeyAssignAggr const &other) = delete;
    //! Construct a key from the values of the global variables.
    //!
    //! The key is constructed in the given target, which is allocated if it
    //! is null.
    static void construct(std::pmr::monotonic_buffer_resource &mbr, Assignment const &ass, VariableVec const &global,
                          AtomKeyAssignAggr *&target);

    //! Get the values of the global variables.
    [[nodiscard]] auto syms() const -> Symbol const *;

  private:
    // NOLINTBEGIN
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    Symbol syms_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
    // NOLINTEND
};

//! State storing all necessary information to ground assignment aggregates
//! whose elements need multiple grounding passes.
class StateAssignAggr : public State {
  public:
    //! A map from global variables to the aggregate representation.
    using AtomMap = BaseAssignAggr::AtomMap;
    //! A map from tuples to their conditions.
    //!
    //! Each value in the map represents an aggregate element. The vector of
    //! condition ids is kept sorted and unique. A small vector is used because
    //! it should commonly have sizes of zero (a fact) or one (a single
    //! condition).
    using ElementMap = Util::ordered_map<ElementKeyAggr *, Util::small_vector<size_t>>;

    //! Initialize an aggregate state.
    StateAssignAggr(VariableVec global, UTerm term, AggregateFunction fun, size_t index)
        : base_{global.size()}, global_{std::move(global)}, term_{std::move(term)}, index_{index}, fun_{fun} {
        assert(fun_ != AggregateFunction::count && index_ != stratified_index);
    }

    //! Get the global variables in the aggregate.
    //!
    //! This does not include the variables of the guard.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the target term to assign values to.
    [[nodiscard]] auto term() const -> Term const &;
    //! Get the update index.
    [[nodiscard]] auto index() const -> size_t;

    //! Propagate enqueued aggregates.
    auto propagate(SymbolStore &store) -> bool;

    //! Insert an aggregate atom (stemming from an aggregate element).
    //!
    //! This function also enqueues freshly inserted atoms to cover the case
    //! that the aggregate matches the empty element set.
    auto insert_atom(EvalContext const &ctx) -> std::pair<AtomMap::iterator, bool>;

    //! Insert an aggregate element.
    void insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmAssignAggrElem &elem);

    //! Get the index of an aggregate atom.
    auto atom_index(AtomMap::iterator it) -> size_t;

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out, bool print_index) const;

    //! Get the underlying atom base.
    [[nodiscard]] auto base() -> BaseAssignAggr &;

    //! Output all previously grounded aggregates.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Mark the symbols held by the state.
    void mark(SymbolCollector &gc) const override;

  private:
    //! Enqueue the given atom for propagation.
    void enqueue_(AtomMap::iterator it);

    BaseAssignAggr base_;
    ElementMap tuples_;
    VariableVec global_;
    UTerm term_;
    std::vector<size_t> queue_;
    std::pmr::monotonic_buffer_resource mbr_;
    AtomKeyAssignAggr *atom_key_ = nullptr;
    size_t index_;
    AggregateFunction fun_;
};

//! A term like object to match assignment aggregates.
class MatchAssignAggr {
  public:
    //! The key to match against.
    using Key = BaseAssignAggr::Key;

    //! Construct the matcher.
    explicit MatchAssignAggr(StateAssignAggr &state) : state_{&state} { eval_.reserve(state_->global().size()); }

    //! Get the variables of the matcher.
    [[nodiscard]] auto vars() const -> VariableSet;

    //! Get the signature of the matcher.
    [[nodiscard]] static auto signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind)
        -> VariableVec;

    //! Match a span of symbols representing an atom or element with the assignment.
    [[nodiscard]] auto match(EvalContext const &ctx, Key key) const -> bool;

    //! Evaluate w.r.t. the given assignment and return a span representing an atom or element.
    [[nodiscard]] auto eval(EvalContext const &ctx) const -> std::optional<Key>;

    //! Print a string representation of the matcher.
    friend auto operator<<(std::ostream &out, MatchAssignAggr const &m) -> std::ostream &;

    //! Get the associated state.
    [[nodiscard]] auto state() const -> StateAssignAggr &;

  private:
    std::vector<Symbol> mutable eval_;
    StateAssignAggr *state_;
};

//! Literal representing an assignment aggregate whose elements need multiple
//! grounding passes.
//!
//! Aggregates whose elements can be grounded in a single pass use
//! LitAssignAggrStrat.
class LitAssignAggr : public Lit, private MatchAssignAggr {
  public:
    //! Construct an assignment aggregate literal.
    explicit LitAssignAggr(StateAssignAggr &state) : MatchAssignAggr{state} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;

    [[nodiscard]] auto do_domain() const -> bool override;

    //! Returns true if the aggregate needs only one grounding pass.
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

    size_t offset_ = invalid_offset;
};

//! Gather aggregate elements of multi-pass assignment aggregates.
//!
//! This class can also be used to derive empty aggregates. A tuple with a
//! neutral element has to be used, which is 0/\#sum/\#sup depending on the
//! type of the aggregate. Count aggregates have to be translated to sum+
//! aggregates beforehand.
class StmAssignAggrElem : public Stm {
  public:
    //! Construct the statement.
    //!
    //! The first num_cond literals of the body must form the aggregate
    //! element's condition and the following literals bind the global
    //! variables of the aggregate.
    StmAssignAggrElem(StateAssignAggr &state, UTermVec tuple, ULitVec body, size_t num_cond, size_t priority,
                      ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, body_{std::move(body)}, node_{node}, num_cond_{num_cond},
          priority_{priority} {}

  private:
    friend class StateAssignAggr;

    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;
    [[nodiscard]] auto do_is_important(size_t index) const -> bool override;
    void do_init([[maybe_unused]] size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    auto get_cond_(EvalContext const &ctx) -> std::pair<size_t, bool>;

    StateAssignAggr *state_;
    ElementKeyAggr *elem_key_ = nullptr;
    UTermVec tuple_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    size_t num_cond_;
    size_t priority_;
    bool logged_ = false;
};

class ElemAssignAggrStrat;

//! The ground representation of a stratified assignment aggregate.
class AtomAssignAggrStrat {
  public:
    //! An element given by its tuple and the ids of its conditions.
    //!
    //! An empty vector of conditions indicates a fact.
    using Elem = std::pair<SymbolSpan, Util::small_vector<size_t>>;

    //! Set the possible values and the elements of the aggregate.
    //!
    //! The elements are only needed if there is more than one value.
    void derive(std::vector<Symbol> values, std::vector<Elem> elems) {
        values_ = std::move(values);
        elems_ = std::move(elems);
        if (!fact()) {
            uids_.resize(values_.size(), invalid_offset);
        }
    }
    //! Get the values the aggregate can take.
    [[nodiscard]] auto values() const -> std::span<Symbol const> { return values_; }
    //! Check if the aggregate has exactly one value, which is then a fact.
    [[nodiscard]] auto fact() const -> bool { return values_.size() == 1; }
    //! Get the elements of the aggregate.
    [[nodiscard]] auto elems() const -> std::span<Elem const> { return elems_; }
    //! Get the unique id of the aggregate with the value at the given index.
    [[nodiscard]] auto uid(size_t index) const -> std::optional<size_t> {
        return uids_[index] != invalid_offset ? std::make_optional(uids_[index]) : std::nullopt;
    }
    //! Mark the aggregate with the value at the given index as defined.
    //!
    //! The element vector is released once all values are defined; the
    //! tuples stay in the buffer they were copied to.
    void define(size_t index, size_t uid) {
        assert(uids_[index] == invalid_offset);
        uids_[index] = uid;
        if (++defined_ == uids_.size()) {
            elems_ = {};
        }
    }

    //! Mark the values and the tuples of the elements.
    void mark(SymbolCollector &gc) const {
        mark_symbols(gc, values_);
        for (auto const &[tuple, conds] : elems_) {
            mark_symbols(gc, tuple);
        }
    }

  private:
    std::vector<Symbol> values_;
    std::vector<Elem> elems_;
    std::vector<size_t> uids_;
    size_t defined_ = 0;
};

//! State to capture a set of stratified assignment aggregates.
//!
//! The elements of an aggregate are grounded once per assignment of the
//! global variables by a nested instantiation.
class StateAssignAggrStrat : public State {
  public:
    //! Construct an empty state.
    StateAssignAggrStrat(VariableVec global, UTerm term, AggregateFunction fun, bool domain)
        : global_{std::move(global)}, term_{std::move(term)},
          atoms_{0, Util::array_hash{global_.size()}, Util::array_equal_to{global_.size()}}, values_{fun}, fun_{fun},
          domain_{domain} {
        assert(fun_ != AggregateFunction::count);
    }

    //! Get the global variables in the aggregate.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the target term to assign values to.
    [[nodiscard]] auto term() const -> Term const &;
    //! Indicates that all literals in conditions are domain.
    [[nodiscard]] auto domain() const -> bool;

    //! Add the aggregate for the global variables in the assignment and make
    //! it the current one.
    //!
    //! Returns true if the aggregate has not been added before.
    [[nodiscard]] auto add(EvalContext const &ctx) -> bool;
    //! Get the index of the current aggregate.
    [[nodiscard]] auto current() const -> size_t;
    //! Get the aggregate with the given index.
    [[nodiscard]] auto atom(size_t index) const -> AtomAssignAggrStrat const &;
    //! Add an element to the current aggregate.
    void add_elem(EvalContext const &ctx, ElemAssignAggrStrat &elem);
    //! Derive the values of the current aggregate once all its elements have
    //! been added.
    void derive(SymbolStore &store);
    //! Output the aggregate with the given index and value index.
    //!
    //! The aggregate is defined when it is output for the first time. Returns
    //! false if the aggregate is a fact.
    [[nodiscard]] auto output_lit(EvalContext const &ctx, size_t index, size_t value, OutputLit &out) -> bool;

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out) const;

    //! Nothing to output because aggregates are defined when they are output.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Mark the symbols held by the state.
    void mark(SymbolCollector &gc) const override;

  private:
    using AtomMap = Util::ordered_map<Symbol const *, AtomAssignAggrStrat, Util::array_hash, Util::array_equal_to>;
    using ElementMap = Util::ordered_map<ElementKeyAggr *, Util::small_vector<size_t>>;

    VariableVec global_;
    UTerm term_;
    AtomMap atoms_;
    // NOTE: the elements and values of the current aggregate; the keys of
    // the elements are released once the aggregate is derived
    std::pmr::monotonic_buffer_resource elem_mbr_;
    ElementMap elems_;
    ElementKeyAggr *elem_key_ = nullptr;
    size_t elem_key_size_ = 0;
    AtomAssignAggr values_;
    std::vector<OutputStm::BdElem> out_elems_;
    std::vector<OutputStm::Guard> out_guards_;
    std::pmr::monotonic_buffer_resource mbr_;
    AtomKeyAssignAggr *atom_key_ = nullptr;
    size_t current_ = 0;
    AggregateFunction fun_;
    bool domain_;
};

//! Gather the elements of a stratified assignment aggregate.
//!
//! Instances are reported by the nested instantiation of the literal.
class ElemAssignAggrStrat : public InstanceCallback {
  public:
    //! Construct the element with the given tuple and condition.
    ElemAssignAggrStrat(StateAssignAggrStrat &state, UTermVec tuple, ULitVec cond, ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, cond_{std::move(cond)}, node_{node} {}

    //! Copy constructor.
    ElemAssignAggrStrat(ElemAssignAggrStrat const &other)
        : state_{other.state_}, tuple_{copy_uvec(other.tuple_)}, cond_{copy_uvec(other.cond_)}, node_{other.node_} {}
    //! Move constructor.
    ElemAssignAggrStrat(ElemAssignAggrStrat &&other) noexcept = default;
    //! Copy assignment.
    auto operator=(ElemAssignAggrStrat const &other) -> ElemAssignAggrStrat & = delete;
    //! Move assignment.
    auto operator=(ElemAssignAggrStrat &&other) noexcept -> ElemAssignAggrStrat & = default;
    //! Destroy the element.
    ~ElemAssignAggrStrat() override = default;

    //! Get the condition of the element.
    [[nodiscard]] auto cond() const -> ULitVec const &;
    //! Get the variables of the element that must be distinguished.
    [[nodiscard]] auto important() const -> VariableSet;

  private:
    friend class StateAssignAggrStrat;

    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateAssignAggrStrat *state_;
    UTermVec tuple_;
    ULitVec cond_;
    ProfileNodeInternal *node_;
    bool logged_ = false;
};

static_assert(std::is_nothrow_move_constructible_v<ElemAssignAggrStrat>);

//! Literal representing a stratified assignment aggregate.
class LitAssignAggrStrat : public Lit {
  public:
    //! Construct an assignment aggregate literal.
    LitAssignAggrStrat(StateAssignAggrStrat &state, std::vector<ElemAssignAggrStrat> elems)
        : state_{&state}, elems_{std::move(elems)} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;

    [[nodiscard]] auto do_domain() const -> bool override;

    [[nodiscard]] auto do_single_pass() const -> bool override;

    [[nodiscard]] auto do_functional() const -> bool override;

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

    StateAssignAggrStrat *state_;
    std::vector<ElemAssignAggrStrat> elems_;
    size_t offset_ = invalid_offset;
    size_t value_ = invalid_offset;
};

//! @}

} // namespace CppClingo::Ground
