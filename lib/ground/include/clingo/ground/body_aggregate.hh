#pragma once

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
#include <clingo/util/index_sequence.hh>
#include <clingo/util/ordered_map.hh>
#include <clingo/util/small_vector.hh>

#include <cassert>
#include <memory_resource>
#include <optional>
#include <ostream>

namespace CppClingo::Ground {

//! @addtogroup ground_bdaggr
//!
//! A body aggregate `F { T : C; ... } R G` applies the aggregate function F
//! to the tuples T whose conditions C hold and compares the result with the
//! guards G. Like for conditional literals, its variables are global if they
//! also occur in the rest of the rule body and local otherwise. An aggregate
//! is grounded once per assignment of its global variables and values of its
//! guards; in the code, it is called an atom. Each assignment of the local
//! variables of an element that satisfies its condition gives one tuple,
//! which collects the ids of all its conditions (a tuple with a fact
//! condition has none and counts for sure). Count aggregates are translated
//! into sum+ aggregates over tuples starting with weight 1.
//!
//! Control::build_bd_lit (lib/control/src/aggregate.cc) decides how a literal
//! is grounded. Aggregates without conditions are handled by LitSimpleAggr.
//! The others are single-pass if no condition depends positively on the
//! component of the rule.
//!
//! **Single-pass aggregates.** The rule body contains a LitBdAggrStrat. When
//! the global variables are bound and the guards evaluated, it grounds the
//! conditions of its elements (ElemBdAggrStrat) with nested Instantiators,
//! like LitCondLitStrat. StateBdAggrStrat adds the tuples to the current
//! atom and, once all are known, computes the bounds of the aggregate value
//! (BoundBdAggr) to decide whether the atom is false, a fact, or derived.
//! Only derived atoms keep their tuples. Except for #sum aggregates, whose
//! weights might be negative, further fact tuples only move the value in one
//! direction, so the nested instantiation stops as soon as the fact tuples
//! gathered so far make the atom false or a fact. The atom is defined in the output
//! the first time a rule instance outputs it; afterward only its id is kept
//! to reuse it.
//!
//! **Multi-pass aggregates.** Otherwise, the rule `H :- B1, A, B2` is grounded
//! by helper statements (StmBdAggrElem) over a StateBdAggr, all with the same
//! priority, and the aggregate literal LitBdAggr:
//!
//! @code{.unparsed}
//! elem(G,T)       :- C, B1.          (one per element)
//! elem(G,neutral) :- B1, neutral R G. (the empty aggregate, if needed)
//! H               :- B1, aggr(G), B2.
//! @endcode
//!
//! where G are the global variables (and guard values). After each priority
//! level, StateBdAggr::propagate accumulates the new tuples of the enqueued
//! atoms and adds the atoms whose bounds match the guards to the base of
//! LitBdAggr. Grounding is monotonic: a matched atom is never retracted, and
//! later tuples still extend it. For the same reason, an atom can only be a
//! fact if the aggregate is monotone. The atoms are output by
//! StateBdAggr::output after each refined component.
//!
//! The translation of the output for the solver is done by the backend
//! (lib/output/src/backend.cc).
//! @{

//! Derivation state of body aggregates.
enum class AtomBdAggrState : uint8_t {
    unknown = 0, //!< The aggregate has not yet been derived.
    derived = 1, //!< The aggregate has been derived.
    fact = 2,    //!< The aggregate has been derived as a fact.
};

//! The lower and upper bound for the value of a body aggregate.
class BoundBdAggr {
  public:
    //! Initialize for the given aggregate function.
    explicit BoundBdAggr(AggregateFunction fun) : bound_{init_(fun)} {}

    //! Accumulate a tuple.
    void accumulate(AggregateFunction fun, SymbolSpan tup, bool fact);

    //! Check if the aggregate matches the guards (first) and is a fact
    //! (second).
    //!
    //! Only the relation of the given non-ground guards is accessed; the
    //! values of their terms are given separately.
    [[nodiscard]] auto propagate(GuardVec const &guards, Symbol const *vals) const -> std::pair<bool, bool>;

    //! Check if the guards are decided by the fact tuples accumulated so far.
    //!
    //! Only fact tuples must have been accumulated. Further fact tuples can
    //! only increase the value of the aggregate (decrease for #min), so the
    //! function returns false if the guards can no longer hold, true if they
    //! hold no matter which tuples follow, and nothing otherwise. This is not
    //! possible for #sum aggregates, whose weights might be negative.
    [[nodiscard]] auto decide(AggregateFunction fun, GuardVec const &guards, Symbol const *vals) const
        -> std::optional<bool>;

  private:
    //! Aggregates operating on numbers do not use symbols to avoid storing
    //! unnecessary intermediate symbols.
    using Bound = std::variant<std::pair<Number, Number>, std::pair<Symbol, Symbol>>;

    static auto init_(AggregateFunction fun) -> Bound;

    Bound bound_;
};

//! Add a condition id to the sorted and unique ids of a tuple.
//!
//! Condition ids are mostly created in increasing order, so they are
//! appended in the common case.
void add_cond(Util::small_vector<size_t> &conds, size_t cond);

//! Output the given condition literals.
//!
//! Returns the id of the condition and whether it is a fact.
auto output_cond(EvalContext const &ctx, std::span<ULit const> lits) -> std::pair<size_t, bool>;

//! Add the condition of a tuple to its condition ids.
//!
//! An empty vector of a tuple that is not fresh indicates that one of its
//! conditions is a fact; then the tuple is skipped and get_cond is not
//! called. Otherwise, get_cond returns the id of the condition and whether
//! it is a fact. The function returns true if the tuple became a fact.
template <class F> auto update_conds(Util::small_vector<size_t> &conds, bool fresh, F &&get_cond) -> bool {
    if (!fresh && conds.empty()) {
        return false;
    }
    auto [cond_id, fact] = std::forward<F>(get_cond)();
    if (!fact) {
        add_cond(conds, cond_id);
        return false;
    }
    conds.clear();
    return true;
}

//! Print the head of an aggregate element.
void print_elem_head(std::ostream &out, VariableVec const &global, UTermVec const &tuple);

//! Helper class to construct symbol arrays identifying aggregate atoms.
//!
//! The array holds the values of the global variables followed by the values
//! of the guards. Its size is not stored here.
class AtomKeyBdAggr;

//! Key for aggregate elements storing their tuple and their aggregate index.
//!
//! The atom index is used to store all elements in one big hash table.
class ElementKeyBdAggr {
  private:
    struct priv_tag {};

  public:
    //! Construct the element.
    ElementKeyBdAggr(priv_tag tag, EvalContext const &ctx, AggregateFunction fun, size_t atom_idx,
                     UTermVec const &tuple, bool &logged, bool &res);
    //! Prevent copying and moving.
    ElementKeyBdAggr(ElementKeyBdAggr const &other) = delete;
    //! Construct an element key evaluating the given tuple.
    //!
    //! The key is constructed in the given target, which is allocated if it
    //! is null. Returns false if the tuple cannot be evaluated or its weight
    //! is irrelevant for the aggregate function.
    [[nodiscard]] static auto construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx,
                                        AggregateFunction fun, size_t atom_idx, UTermVec const &tuple, bool &logged,
                                        ElementKeyBdAggr *&target) -> bool;

    //! Get the tuple.
    [[nodiscard]] auto span() const -> SymbolSpan;
    //! Compute a hash for the key.
    [[nodiscard]] auto hash() const -> size_t;
    //! Compare to element keys.
    friend auto operator==(ElementKeyBdAggr const &a, ElementKeyBdAggr const &b) -> bool;

  private:
    // Note that these two could be combined to save a little bit of memory.
    size_t n_;
    size_t atom_idx_;
    // NOLINTBEGIN
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    Symbol syms_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
    // NOLINTEND
};

//! Extensible ground representation of multi-pass body aggregates.
class AtomBdAggr {
  public:
    //! Initialize for the given aggregate function.
    explicit AtomBdAggr(AggregateFunction fun) : bound_{fun} {}

    //! Get the bound of the aggregate.
    [[nodiscard]] auto bound() -> BoundBdAggr &;

    //! Get the index of the aggregate.
    //!
    //! It must be derived first.
    [[nodiscard]] auto derived_idx() const -> size_t;
    //! Set the derived index of the aggregate.
    //!
    //! It must be derived first.
    void derived_idx(size_t idx);

    //! Get the derived state of the aggregate atom.
    [[nodiscard]] auto state() const -> AtomBdAggrState;
    //! Set the derived state of the aggregate atom.
    //!
    //! It must only be derived once.
    void state(AtomBdAggrState state);

    //! Enqueue the atom for propagation.
    auto enqueue() -> bool;
    //! Dequeue the atom after propagation.
    //!
    //! Also marks elements as propagated.
    void dequeue();

    //! Add a new element.
    void add_elem(size_t idx);
    //! Get the aggregate elements.
    [[nodiscard]] auto elems() const -> std::span<size_t const>;
    //! Get the aggregate elements to propagate.
    [[nodiscard]] auto todo() -> std::span<size_t const>;

    //! Get the unique id of the aggregate.
    [[nodiscard]] auto uid() const -> std::optional<size_t>;

    //! Set the unique id of the aggregate.
    void uid(size_t uid);

  private:
    std::vector<size_t> elems_;
    BoundBdAggr bound_;
    size_t propagated_ = 0;
    size_t derived_idx_ = 0;
    size_t uid_ = invalid_offset;
    AtomBdAggrState state_ = AtomBdAggrState::unknown;
    bool enqueued_ = false;
};

//! The base capturing derived body aggregate atoms.
class BaseBdAggr : public BaseImpl<Symbol const *, BaseBdAggr> {
  public:
    using BaseImpl::contains;
    //! Map containing the atoms.
    using AtomMap = Util::ordered_map<Symbol const *, AtomBdAggr, Util::array_hash, Util::array_equal_to>;

    //! Construct an empty base.
    explicit BaseBdAggr(size_t size) : atoms_{0, Util::array_hash{size}, Util::array_equal_to{size}} {}

    //! Check if the given atom is a fact.
    //!
    //! This function does not take into account to which generation an atom belongs.
    //! It can also return true for atoms added to upcoming generations.
    auto is_fact(Symbol const *sym) const -> bool;
    //! Add an atom to the base.
    //!
    //! This function should be called during propagation if an aggregate can match.
    void add(AtomMap::iterator it);

    //! Get the number of derived atoms.
    [[nodiscard]] auto size() const -> size_t;

    //! Get the atom index of the given symbol.
    //!
    //! Note that only derived atoms have indices.
    auto index(Symbol const *sym) const -> size_t;
    //! Get the i-th atom in the base.
    auto nth(size_t i) const -> AtomMap::const_iterator;
    //! Get the i-th atom in the base.
    auto nth(size_t i) -> AtomMap::iterator;

    //! Get the underlying atom map (includes atoms not yet derived).
    [[nodiscard]] auto atoms() -> AtomMap &;

  private:
    AtomMap atoms_;
    Util::index_sequence<size_t> derived_;
};

class StmBdAggrElem;

//! State storing all necessary information to ground multi-pass body
//! aggregates.
class StateBdAggr : public State {
  public:
    //! A map from global variables (including the guards) to the aggregate representation.
    using AtomMap = BaseBdAggr::AtomMap;
    //! A map from tuples to their conditions.
    //!
    //! Each value in the map represents an aggregate element. The vector of
    //! condition ids is kept sorted and unique. A small vector is used because
    //! it should commonly have sizes of zero (a fact) or one (a single
    //! conditions).
    using ElementMap = Util::ordered_map<ElementKeyBdAggr *, Util::small_vector<size_t>>;

    //! Initialize an aggregate state.
    StateBdAggr(std::pmr::monotonic_buffer_resource &mbr, VariableVec global, GuardVec guards, AggregateFunction fun,
                size_t index, bool domain, bool monotone)
        : base_{global.size()}, global_{std::move(global)}, guards_{std::move(guards)}, mbr_{&mbr}, index_{index},
          fun_{fun}, domain_{domain}, monotone_{monotone} {}

    //! Get the global variables in the aggregate.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the non-ground guards of the aggregate.
    [[nodiscard]] auto guards() const -> GuardVec const &;
    //! Indicates that all aggregate elements are domain.
    //!
    //! That is, all the bases of literals in conditions are domain and all
    //! negative literals are stratified.
    //!
    //! Only considers the elements of the aggregate.
    [[nodiscard]] auto domain() const -> bool;
    //! Indicates that the aggregate is monotone.
    //!
    //! Neither takes the sign of the aggregate nor its elements into account.
    [[nodiscard]] auto monotone() const -> bool;
    //! Get the update index.
    [[nodiscard]] auto index() const -> size_t;

    //! Propagate enqueued aggregates.
    auto propagate() -> bool;

    //! Insert an aggregate atom (stemming from an aggregate element).
    //!
    //! This function also enqueues freshly inserted atoms to cover the case
    //! that the aggregate matches the empty element set.
    auto insert_atom(EvalContext const &ctx) -> std::optional<std::pair<AtomMap::iterator, bool>>;

    //! Insert a previously evaluated atom.
    //!
    //! This functions can be used to ensure the presence of an atom that has not yet been derived.
    auto insert_atom(Symbol const *tuple) -> AtomMap::iterator;

    //! Insert an aggregate element.
    void insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmBdAggrElem &elem);

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out, bool print_index) const;

    //! Get the underlying atom base.
    [[nodiscard]] auto base() -> BaseBdAggr &;

    //! Output all previously output aggregates.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;

  private:
    //! Enqueue an atom for propagation.
    void enqueue_(AtomMap::iterator it);

    //! Get the index of an aggregate atom.
    //!
    //! This index also captures not yet derived atoms.
    auto atom_index_(AtomMap::iterator it) -> size_t;

    BaseBdAggr base_;
    ElementMap tuples_;
    VariableVec global_;
    GuardVec guards_;
    std::vector<size_t> queue_;
    std::pmr::monotonic_buffer_resource *mbr_;
    AtomKeyBdAggr *atom_key_ = nullptr;
    size_t index_;
    AggregateFunction fun_;
    bool domain_;
    bool monotone_;
};

//! A term like object used to match body aggregates.
class MatchBdAggr {
  public:
    //! The key to match against.
    using Key = Symbol const *;

    //! Construct the matcher.
    explicit MatchBdAggr(StateBdAggr &state) : state_{&state} {
        eval_.reserve(state_->global().size() + state_->guards().size());
    }

    //! Get the variables of the matcher.
    [[nodiscard]] auto vars() const -> VariableSet;

    //! Get the signature of the matcher.
    [[nodiscard]] static auto signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind)
        -> VariableVec;

    //! Match a span of symbols representing an atom or element with the assignment.
    [[nodiscard]] auto match(EvalContext const &ctx, Symbol const *sym) const -> bool;

    //! Evaluate w.r.t. the given assignment and return a span representing an atom or element.
    [[nodiscard]] auto eval(EvalContext const &ctx) const -> std::optional<Symbol const *>;

    //! Print a string representation of the matcher.
    friend auto operator<<(std::ostream &out, MatchBdAggr const &m) -> std::ostream &;

    //! Get the associated state.
    [[nodiscard]] auto state() const -> StateBdAggr &;

  private:
    std::vector<Symbol> mutable eval_;
    StateBdAggr *state_;
};

//! Literal representing a body aggregate whose elements need multiple
//! grounding passes.
//!
//! Aggregates whose elements can be grounded in a single pass use
//! LitBdAggrStrat.
class LitBdAggr : public Lit, private MatchBdAggr {
  public:
    //! Construct the aggregate literal.
    LitBdAggr(StateBdAggr &state, Sign sign) : MatchBdAggr{state}, sign_{sign} {
        assert(state.index() != stratified_index);
    }

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;

    //! Returns true if matching aggregates are always facts.
    //!
    //! The function can only return true if all literals in elements are
    //! domain and the aggregate is positive and monotone.
    [[nodiscard]] auto do_domain() const -> bool override;

    //! Returns true if the aggregate needs only one grounding pass.
    [[nodiscard]] auto do_single_pass() const -> bool override;

    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;

    [[nodiscard]] auto do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> override;

    void do_print(std::ostream &out) const override;

    auto do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool override;

    [[nodiscard]] auto do_copy() const -> ULit override;

    [[nodiscard]] auto do_hash() const -> size_t override;

    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;

    size_t offset_ = invalid_offset;
    Symbol const *symbol_ = nullptr;
    Sign sign_;
};

//! Gather aggregate elements of multi-pass body aggregates.
//!
//! This class can also be used to derive empty aggregates. A tuple with a
//! neutral element has to be used, which is 0/\#sum/\#sup depending on the
//! type of the aggregate. Count aggregates have to be translated to sum+
//! aggregates beforehand.
class StmBdAggrElem : public Stm {
  public:
    //! Construct the statement.
    //!
    //! The first num_cond literals of the body must form the aggregate
    //! element's condition. The following literals bind the global variables
    //! of the aggregate.
    StmBdAggrElem(StateBdAggr &state, UTermVec tuple, ULitVec body, size_t num_cond, size_t priority,
                  ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, body_{std::move(body)}, node_{node}, num_cond_{num_cond},
          priority_{priority} {}

  private:
    friend class StateBdAggr;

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

    StateBdAggr *state_;
    ElementKeyBdAggr *elem_key_ = nullptr;
    UTermVec tuple_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    size_t num_cond_;
    size_t priority_;
    bool logged_ = false;
};

//! The state of a single-pass body aggregate for one assignment of its
//! global variables.
//!
//! The aggregate is defined when it is output for the first time. Afterward,
//! only its unique id is kept.
class AtomBdAggrStrat {
  public:
    //! An element given by its tuple and the ids of its conditions.
    //!
    //! An empty vector of conditions indicates a fact.
    using Elem = std::pair<SymbolSpan, Util::small_vector<size_t>>;

    //! Get the derived state of the aggregate.
    [[nodiscard]] auto state() const -> AtomBdAggrState { return state_; }
    //! Set the derived state and the elements of the aggregate.
    void derive(AtomBdAggrState state, std::vector<Elem> elems) {
        assert(state_ == AtomBdAggrState::unknown);
        state_ = state;
        elems_ = std::move(elems);
    }
    //! Get the elements of the aggregate.
    [[nodiscard]] auto elems() const -> std::span<Elem const> { return elems_; }
    //! Get the unique id of the aggregate.
    [[nodiscard]] auto uid() const -> std::optional<size_t> {
        return uid_ != invalid_offset ? std::make_optional(uid_) : std::nullopt;
    }
    //! Mark the aggregate as defined with the given unique id.
    //!
    //! This releases the element vector; the tuples stay in the buffer they
    //! were copied to.
    void define(size_t uid) {
        assert(uid_ == invalid_offset && state_ == AtomBdAggrState::derived);
        uid_ = uid;
        elems_ = {};
    }

  private:
    std::vector<Elem> elems_;
    size_t uid_ = invalid_offset;
    AtomBdAggrState state_ = AtomBdAggrState::unknown;
};

class ElemBdAggrStrat;

//! State to capture a set of single-pass body aggregates.
//!
//! The elements of an aggregate are grounded once per assignment of the
//! global variables by a nested instantiation.
class StateBdAggrStrat : public State {
  public:
    //! Construct an empty state.
    StateBdAggrStrat(std::pmr::monotonic_buffer_resource &mbr, VariableVec global, GuardVec guards,
                     AggregateFunction fun, bool domain)
        : global_{std::move(global)}, guards_{std::move(guards)},
          // NOTE: the global variables include the variables of the guards,
          // so they determine the guard values in the keys
          atoms_{0, Util::array_hash{global_.size()}, Util::array_equal_to{global_.size()}}, facts_{fun}, mbr_{&mbr},
          fun_{fun}, domain_{domain} {}

    //! Get the global variables in the aggregate.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Indicates that all literals in conditions are domain.
    [[nodiscard]] auto domain() const -> bool;

    //! Add the aggregate for the global variables in the assignment and make
    //! it the current one.
    //!
    //! Returns true if the aggregate has not been added before and nothing if
    //! a guard cannot be evaluated.
    [[nodiscard]] auto add(EvalContext const &ctx) -> std::optional<bool>;
    //! Get the index of the current aggregate.
    [[nodiscard]] auto current() const -> size_t;
    //! Get the aggregate with the given index.
    [[nodiscard]] auto atom(size_t index) const -> AtomBdAggrStrat const &;
    //! Add an element to the current aggregate.
    //!
    //! Returns false if the aggregate is decided by its fact elements so
    //! that no further elements are needed.
    [[nodiscard]] auto add_elem(EvalContext const &ctx, ElemBdAggrStrat &elem) -> bool;
    //! Check if the current aggregate is decided by its fact elements.
    [[nodiscard]] auto decided() const -> bool;
    //! Derive the current aggregate once all its elements have been added or
    //! it has been decided.
    void derive();
    //! Output the literal with the given sign for the aggregate with the
    //! given index.
    //!
    //! The aggregate is defined when it is output for the first time. Returns
    //! false if the literal is a fact.
    [[nodiscard]] auto output_lit(EvalContext const &ctx, size_t index, Sign sign, OutputLit &out) -> bool;

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out) const;

    //! Nothing to output because aggregates are defined when they are output.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;

  private:
    using AtomMap = Util::ordered_map<Symbol const *, AtomBdAggrStrat, Util::array_hash, Util::array_equal_to>;
    using ElementMap = Util::ordered_map<ElementKeyBdAggr *, Util::small_vector<size_t>>;

    VariableVec global_;
    GuardVec guards_;
    AtomMap atoms_;
    // NOTE: the elements of the current aggregate and the bound of its facts;
    // the keys of the elements are released once the aggregate is derived
    std::pmr::monotonic_buffer_resource elem_mbr_;
    ElementMap elems_;
    ElementKeyBdAggr *elem_key_ = nullptr;
    size_t elem_key_size_ = 0;
    BoundBdAggr facts_;
    std::optional<bool> decided_;
    std::vector<OutputStm::BdElem> out_elems_;
    std::vector<OutputStm::Guard> out_guards_;
    std::pmr::monotonic_buffer_resource *mbr_;
    AtomKeyBdAggr *atom_key_ = nullptr;
    size_t current_ = 0;
    AggregateFunction fun_;
    bool domain_;
};

//! Gather the elements of a single-pass body aggregate.
//!
//! Instances are reported by the nested instantiation of the literal.
class ElemBdAggrStrat : public InstanceCallback {
  public:
    //! Construct the element with the given tuple and condition.
    ElemBdAggrStrat(StateBdAggrStrat &state, UTermVec tuple, ULitVec cond, ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, cond_{std::move(cond)}, node_{node} {}

    //! Copy constructor.
    ElemBdAggrStrat(ElemBdAggrStrat const &other)
        : state_{other.state_}, tuple_{copy_uvec(other.tuple_)}, cond_{copy_uvec(other.cond_)}, node_{other.node_} {}
    //! Move constructor.
    ElemBdAggrStrat(ElemBdAggrStrat &&other) noexcept = default;
    //! Copy assignment.
    auto operator=(ElemBdAggrStrat const &other) -> ElemBdAggrStrat & = delete;
    //! Move assignment.
    auto operator=(ElemBdAggrStrat &&other) noexcept -> ElemBdAggrStrat & = default;
    //! Destroy the element.
    ~ElemBdAggrStrat() override = default;

    //! Get the condition of the element.
    [[nodiscard]] auto cond() const -> ULitVec const &;
    //! Get the variables of the element that must be distinguished.
    [[nodiscard]] auto important() const -> VariableSet;

  private:
    friend class StateBdAggrStrat;

    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateBdAggrStrat *state_;
    UTermVec tuple_;
    ULitVec cond_;
    ProfileNodeInternal *node_;
    bool logged_ = false;
};

static_assert(std::is_nothrow_move_constructible_v<ElemBdAggrStrat>);

//! Literal representing a body aggregate whose elements can be grounded in a
//! single pass.
class LitBdAggrStrat : public Lit {
  public:
    //! Construct the aggregate literal.
    LitBdAggrStrat(StateBdAggrStrat &state, std::vector<ElemBdAggrStrat> elems, Sign sign)
        : state_{&state}, elems_{std::move(elems)}, sign_{sign} {}

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;
    //! Returns true if matching aggregates are always facts.
    //!
    //! The function can only return true if all literals in elements are
    //! domain.
    //!
    //! Note that there is no need for a stratified index. There can be
    //! recursion through the body prefix.
    [[nodiscard]] auto do_domain() const -> bool override;
    //! Returns true if the aggregate needs only one grounding pass.
    [[nodiscard]] auto do_single_pass() const -> bool override;
    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override;
    [[nodiscard]] auto do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override;
    [[nodiscard]] auto do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> override;
    void do_print(std::ostream &out) const override;
    auto do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool override;
    [[nodiscard]] auto do_copy() const -> ULit override;
    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;

    StateBdAggrStrat *state_;
    std::vector<ElemBdAggrStrat> elems_;
    size_t offset_ = invalid_offset;
    Sign sign_;
};

//! @}

} // namespace CppClingo::Ground
