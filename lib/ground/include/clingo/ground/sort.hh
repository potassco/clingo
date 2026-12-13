#pragma once

#include <clingo/ground/assignment_aggregate.hh>
#include <clingo/ground/base.hh>
#include <clingo/ground/instantiator.hh>
#include <clingo/ground/literal.hh>
#include <clingo/ground/matcher.hh>
#include <clingo/ground/profile.hh>
#include <clingo/ground/statement.hh>
#include <clingo/ground/term.hh>

#include <clingo/core/core.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/hash.hh>
#include <clingo/util/ordered_map.hh>
#include <clingo/util/small_vector.hh>

#include <map>
#include <memory_resource>

namespace CppClingo::Ground {

//! @addtogroup ground_sortaggr
//!
//! A sort aggregate `(X,Y) = #sort { T : C; ... }` holds for each pair X<Y
//! of values that are consecutive among the first terms of the tuples T
//! whose conditions C hold. Like for assignment aggregates, the global
//! variables are the variables of the elements that also occur in the rest
//! of the rule body, and an aggregate is grounded once per assignment of
//! them; in the code, it is called an atom. A pair is possible if no value
//! of a fact tuple lies between its values, and it is a fact if both values
//! stem from fact tuples and no other value lies between them.
//!
//! Control::build_sort (lib/control/src/statement.cc) decides how a literal
//! is grounded. It is single-pass if no condition depends positively on the
//! component of the rule.
//!
//! **Single-pass aggregates.** The rule body contains a LitSortAggrStrat.
//! When the global variables are bound, it grounds the conditions of its
//! elements (ElemSortAggrStrat) with nested Instantiators, and
//! StateSortAggrStrat derives the pairs of the current atom
//! (AtomSortAggrStrat). A pair is defined in the output the first time a
//! rule instance outputs it.
//!
//! **Multi-pass aggregates.** Otherwise, helper statements (StmSortAggrElem)
//! add the tuples of the elements to a StateSortAggr. After each priority
//! level, StateSortAggr::propagate accumulates the new values of the
//! enqueued atoms (AtomSortAggr) and adds the pairs of atoms and new pairs to
//! the base matched by LitSortAggr. The pairs are output by
//! StateSortAggr::output with the elements of their two values and of the
//! values in between.
//!
//! **Example.** In the program
//!
//! @code{.unparsed}
//! q(1). q(4). q(7). { q(2) }.
//! next(X,Y) :- (X,Y) = #sort { V : q(V) }.
//! @endcode
//!
//! the aggregate has no global variables, so there is a single atom, and
//! its condition is single-pass. The pair (4,7) is a fact because both values
//! stem from fact tuples and no other value lies between them. The pairs
//! (1,2) and (2,4) need q(2), and the pair (1,4) needs it to be false:
//!
//! @code{.unparsed}
//! next(4,7).
//! next(1,2) :- (1,2) = #sort { 1; 2: q(2) }.
//! next(1,4) :- (1,4) = #sort { 1; 2: q(2); 4 }.
//! next(2,4) :- (2,4) = #sort { 2: q(2); 4 }.
//! @endcode
//!
//! Adding the rule `q(8) :- next(4,7).` makes the aggregate multi-pass. Then
//! pairs are never facts because later values might lie between them, so
//! (4,7) is output as `next(4,7) :- (4,7) = #sort { 4; 7 }.`, and the later
//! value 8 adds the pair `next(7,8) :- (7,8) = #sort { 7; 8: q(8) }.`.
//!
//! @{

//! Extensible ground representation of multi-pass sort aggregates.
class AtomSortAggr {
  public:
    //! The state of a value provided by some element.
    struct ValueState {
        bool fact;       //!< value is provided by a fact
        bool propagated; //!< whether the value has been propagated
    };
    //! The set of symbols accumulated by the sort aggregate atom.
    using Values = std::map<Symbol, ValueState>;
    //! The set of symbol pairs derived from the values.
    //!
    //! The symbols represents a pair of two symbols where the first might
    //! directly precede the second.
    using Pairs = std::vector<Symbol>;
    //! The elements of the sort aggregate.
    using Elems = Util::small_vector<size_t>;

    //! Initialize an empty aggregate.
    AtomSortAggr() = default;

    //! Accumulate a symbol.
    void accumulate(Symbol sym, bool fact);
    //! Add the pairs of values that became possible since the last
    //! propagation to the given vector.
    void todo_pairs(SymbolStore &store, Pairs &pairs);

    //! Add a new element.
    void add_elem(size_t idx);
    //! Get the aggregate elements.
    [[nodiscard]] auto elems() const -> std::span<size_t const>;
    //! Enqueue aggregate to propagate its elements.
    [[nodiscard]] auto enqueue() -> bool;
    //! Dequeue an aggregate whose elements have been propagated.
    void dequeue();
    //! Get the elements that have to be propagated.
    [[nodiscard]] auto todo_elems() -> std::span<size_t const>;

    //! Mark the accumulated values.
    void mark(SymbolCollector &gc) const {
        for (auto const &[sym, state] : values_) {
            gc.mark(sym);
        }
    }

  private:
    Elems elems_;
    Values values_;
    ptrdiff_t propagated_elems_ = 0;
    bool dirty_ = false;
    bool enqueued_ = false;
};

//! The base capturing derived sort aggregate atoms.
//!
//! It uses a pair of atom index (determined by the global variables of the
//! aggregate) and symbol pair as key.
class BaseSortAggr : public BaseImpl<std::pair<size_t, Symbol>, BaseSortAggr> {
  public:
    using BaseImpl::contains;
    using BaseImpl::Key;
    //! Map containing the atoms.
    using AtomMap = Util::ordered_map<Symbol const *, AtomSortAggr, Util::array_hash, Util::array_equal_to>;
    //! Map containing the derived atoms and their values.
    using AtomSet = Util::ordered_map<Key, size_t>;

    //! Construct an empty base.
    explicit BaseSortAggr(size_t size) : atoms_{0, Util::array_hash{size}, Util::array_equal_to{size}} {}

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

class StmSortAggrElem;

//! State storing all necessary information to ground sort aggregates whose
//! elements need multiple grounding passes.
class StateSortAggr : public State {
  public:
    //! Keys for aggregate elements storing their aggregate atom index and symbol pair.
    //!
    //! The atom index is used to store all elements in one big hash table.
    using ElementKey = std::pair<size_t, Symbol>;

    //! A map from global variables to the aggregate representation.
    using AtomMap = BaseSortAggr::AtomMap;
    //! A map from values to their conditions.
    //!
    //! Each value in the map represents an aggregate element. The vector of
    //! condition ids is kept sorted and unique. A small vector is used because
    //! it should commonly have sizes of zero (a fact) or one (a single
    //! condition).
    using ElementMap = Util::ordered_map<ElementKey, Util::small_vector<size_t>>;

    //! Initialize an aggregate state.
    StateSortAggr(VariableVec global, UTerm term, size_t index)
        : base_{global.size()}, global_{std::move(global)}, term_{std::move(term)}, index_{index} {
        assert(index_ != stratified_index);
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
    //! Fresh atoms are not enqueued because an aggregate without elements has
    //! no pairs.
    auto insert_atom(EvalContext const &ctx) -> AtomMap::iterator;

    //! Insert an aggregate element.
    void insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmSortAggrElem &elem);

    //! Get the index of an aggregate atom.
    auto atom_index(AtomMap::iterator it) -> size_t;

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out, bool print_index) const;

    //! Get the underlying atom base.
    [[nodiscard]] auto base() -> BaseSortAggr &;

    //! Output all previously grounded aggregates.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Mark the symbols held by the state.
    void mark(SymbolCollector &gc) const override;

  private:
    //! Enqueue the given atom for propagation.
    void enqueue_(AtomMap::iterator it);

    BaseSortAggr base_;
    ElementMap tuples_;
    VariableVec global_;
    UTerm term_;
    std::vector<size_t> queue_;
    // NOTE: the pairs of the atom being propagated
    AtomSortAggr::Pairs pairs_;
    std::pmr::monotonic_buffer_resource mbr_;
    AtomKeyAssignAggr *atom_key_ = nullptr;
    size_t index_;
};

//! A term like object to match sort aggregates.
class MatchSortAggr {
  public:
    //! The key to match against.
    using Key = BaseSortAggr::Key;

    //! Construct the matcher.
    explicit MatchSortAggr(StateSortAggr &state) : state_{&state} { eval_.reserve(state_->global().size()); }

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
    friend auto operator<<(std::ostream &out, MatchSortAggr const &m) -> std::ostream &;

    //! Get the associated state.
    [[nodiscard]] auto state() const -> StateSortAggr &;

  private:
    std::vector<Symbol> mutable eval_;
    StateSortAggr *state_;
};

//! Literal representing a sort aggregate whose elements need multiple
//! grounding passes.
//!
//! Aggregates whose elements can be grounded in a single pass use
//! LitSortAggrStrat.
class LitSortAggr : public Lit, private MatchSortAggr {
  public:
    //! Construct a sort aggregate literal.
    explicit LitSortAggr(StateSortAggr &state) : MatchSortAggr{state} {}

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

//! Gather aggregate elements of multi-pass sort aggregates.
class StmSortAggrElem : public Stm {
  public:
    //! Construct the statement.
    //!
    //! The first num_cond literals of the body must form the aggregate
    //! element's condition and the following literals bind the global
    //! variables of the aggregate.
    StmSortAggrElem(StateSortAggr &state, UTermVec tuple, ULitVec body, size_t num_cond, size_t priority,
                    ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, body_{std::move(body)}, node_{node}, num_cond_{num_cond},
          priority_{priority} {}

  private:
    friend class StateSortAggr;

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

    StateSortAggr *state_;
    UTermVec tuple_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    size_t num_cond_;
    size_t priority_;
};

class ElemSortAggrStrat;

//! The ground representation of a stratified sort aggregate.
class AtomSortAggrStrat {
  public:
    //! An element given by its value and the ids of its conditions.
    //!
    //! An empty vector of conditions indicates a fact.
    using Elem = std::pair<Symbol, Util::small_vector<size_t>>;
    //! A pair of values that might be consecutive.
    struct Pair {
        Symbol sym;                  //!< the tuple of the two values
        size_t first;                //!< the index of the element of the first value
        size_t last;                 //!< the index of the element of the second value
        bool fact;                   //!< whether the values are consecutive facts
        size_t uid = invalid_offset; //!< the unique id once the pair is defined
    };

    //! Set the pairs and the elements of the aggregate.
    //!
    //! The pairs must be sorted by their symbols and the elements by their
    //! values. The elements are only kept if some pair is not a fact.
    void derive(std::vector<Pair> pairs, std::vector<Elem> elems);
    //! Get the pairs sorted by their symbols.
    [[nodiscard]] auto pairs() const -> std::span<Pair const>;
    //! Get the elements from the first to the second value of the given pair.
    [[nodiscard]] auto elems(Pair const &pair) const -> std::span<Elem const>;
    //! Get the unique id of the pair with the given index.
    [[nodiscard]] auto uid(size_t index) const -> std::optional<size_t>;
    //! Mark the pair with the given index as defined.
    //!
    //! The elements are released once all pairs that are not facts are
    //! defined.
    void define(size_t index, size_t uid);

    //! Mark the symbols of the pairs and elements.
    void mark(SymbolCollector &gc) const {
        for (auto const &pair : pairs_) {
            gc.mark(pair.sym);
        }
        for (auto const &[sym, conds] : elems_) {
            gc.mark(sym);
        }
    }

  private:
    std::vector<Pair> pairs_;
    std::vector<Elem> elems_;
    size_t open_ = 0;
};

//! State to capture a set of stratified sort aggregates.
//!
//! The elements of an aggregate are grounded once per assignment of the
//! global variables by a nested instantiation.
class StateSortAggrStrat : public State {
  public:
    //! Construct an empty state.
    StateSortAggrStrat(VariableVec global, UTerm term, bool domain)
        : global_{std::move(global)}, term_{std::move(term)},
          atoms_{0, Util::array_hash{global_.size()}, Util::array_equal_to{global_.size()}}, domain_{domain} {}

    //! Get the global variables in the aggregate.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the target term to assign pairs to.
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
    [[nodiscard]] auto atom(size_t index) const -> AtomSortAggrStrat const &;
    //! Add an element to the current aggregate.
    void add_elem(EvalContext const &ctx, ElemSortAggrStrat &elem);
    //! Derive the pairs of the current aggregate once all its elements have
    //! been added.
    void derive(SymbolStore &store);
    //! Output the aggregate with the given index and pair index.
    //!
    //! The aggregate is defined when it is output for the first time. Returns
    //! false if the pair is a fact.
    [[nodiscard]] auto output_lit(EvalContext const &ctx, size_t index, size_t pair, OutputLit &out) -> bool;

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out) const;

    //! Nothing to output because aggregates are defined when they are output.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Mark the symbols held by the state.
    void mark(SymbolCollector &gc) const override;

  private:
    using AtomMap = Util::ordered_map<Symbol const *, AtomSortAggrStrat, Util::array_hash, Util::array_equal_to>;
    using ElementMap = Util::ordered_map<Symbol, Util::small_vector<size_t>>;

    VariableVec global_;
    UTerm term_;
    AtomMap atoms_;
    // NOTE: the elements of the current aggregate
    ElementMap elems_;
    std::vector<std::pair<Symbol, IndexSpan>> out_elems_;
    std::pmr::monotonic_buffer_resource mbr_;
    AtomKeyAssignAggr *atom_key_ = nullptr;
    size_t current_ = 0;
    bool domain_;
};

//! Gather the elements of a stratified sort aggregate.
//!
//! Instances are reported by the nested instantiation of the literal.
class ElemSortAggrStrat : public InstanceCallback {
  public:
    //! Construct the element with the given tuple and condition.
    ElemSortAggrStrat(StateSortAggrStrat &state, UTermVec tuple, ULitVec cond, ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, cond_{std::move(cond)}, node_{node} {}

    //! Copy constructor.
    ElemSortAggrStrat(ElemSortAggrStrat const &other)
        : state_{other.state_}, tuple_{copy_uvec(other.tuple_)}, cond_{copy_uvec(other.cond_)}, node_{other.node_} {}
    //! Move constructor.
    ElemSortAggrStrat(ElemSortAggrStrat &&other) noexcept = default;
    //! Copy assignment.
    auto operator=(ElemSortAggrStrat const &other) -> ElemSortAggrStrat & = delete;
    //! Move assignment.
    auto operator=(ElemSortAggrStrat &&other) noexcept -> ElemSortAggrStrat & = default;
    //! Destroy the element.
    ~ElemSortAggrStrat() override = default;

    //! Get the condition of the element.
    [[nodiscard]] auto cond() const -> ULitVec const &;
    //! Get the variables of the element that must be distinguished.
    [[nodiscard]] auto important() const -> VariableSet;

  private:
    friend class StateSortAggrStrat;

    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateSortAggrStrat *state_;
    UTermVec tuple_;
    ULitVec cond_;
    ProfileNodeInternal *node_;
};

static_assert(std::is_nothrow_move_constructible_v<ElemSortAggrStrat>);

//! Literal representing a stratified sort aggregate.
class LitSortAggrStrat : public Lit {
  public:
    //! Construct a sort aggregate literal.
    LitSortAggrStrat(StateSortAggrStrat &state, std::vector<ElemSortAggrStrat> elems)
        : state_{&state}, elems_{std::move(elems)} {}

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

    StateSortAggrStrat *state_;
    std::vector<ElemSortAggrStrat> elems_;
    size_t offset_ = invalid_offset;
    size_t pair_ = invalid_offset;
};

//! @}

} // namespace CppClingo::Ground
