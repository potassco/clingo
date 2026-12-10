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
#include <ostream>

namespace CppClingo::Ground {

//! @addtogroup ground_hdaggr
//!
//! A head aggregate `L F { T : H : C; ... } U :- B.` lets the heads H of the
//! elements whose conditions C hold be chosen such that the aggregate
//! function F applied to their tuples T lies within the guards L and U. Its
//! variables are global if they also occur in the body B or the guards;
//! the aggregate is grounded once per assignment of them, and in the code,
//! it is called an atom.
//!
//! Control::build_hd_lit (lib/control/src/aggregate.cc) translates
//! aggregates without guards into one choice rule `{ H } :- B, C.` per
//! element with an atom as head; check literals drop the elements whose
//! tuples cannot be evaluated or whose weights are invalid. Otherwise, count
//! aggregates and sum aggregates with non-negative constant weights become
//! sum+ aggregates (count aggregates over tuples starting with weight 1),
//! and the rule is grounded by the following statements over a StateHdAggr:
//!
//! @code{.unparsed}
//! aggr(G)     :- B.              (StmHdAggr)
//! elem(G,H,T) :- aggr(G), C.     (StmHdAggrElem, one per element)
//! @endcode
//!
//! where G are the global variables and guard values. StmHdAggr has a lower
//! priority than the element statements, so the atoms of a generation are
//! known when the elements are gathered; it also outputs the rule of the
//! atom. Each tuple collects the pairs of heads and conditions of its
//! elements; elements with invalid weights are dropped. After the element
//! statements of a generation, StateHdAggr::propagate derives the heads of
//! new elements. If all conditions are single-pass, all elements of an atom
//! are known when it is first propagated: then the value of the aggregate is
//! bounded, where a tuple counts for sure if one of its pairs has a fact
//! condition and a fact (or `#true`) head, and the heads are only derived if
//! the guards can be satisfied. Unlike in body aggregates, elements with
//! neutral weights are kept because their heads can still be chosen. The
//! atoms are output by StateHdAggr::output after each refined component; the
//! heads of atoms whose guards cannot be satisfied are not derived, and the
//! unsatisfiable guards make the body false.
//!
//! **Example.** In the program
//!
//! @code{.unparsed}
//! item(a,2). item(b,1). item(c,3). bag(1). { bag(2) }. min(1,4). min(2,7).
//! #sum { W,I : in(B,I) : item(I,W) } >= M :- bag(B), min(B,M).
//! p(B) :- in(B,I).
//! @endcode
//!
//! B and M are global, and the conditions are single-pass. For bag 1, the
//! weights can reach 4, so the heads in(1,a), in(1,b), and in(1,c) are
//! derived and the rules for p(1) are grounded. For bag 2, the weights sum
//! to at most 6, so the guard cannot hold: no heads are derived, no rules for
//! p(2) are grounded, and the output
//!
//! @code{.unparsed}
//! #sum { 2,a: in(2,a); 1,b: in(2,b); 3,c: in(2,c) } >= 7 :- bag(2).
//! @endcode
//!
//! only makes bag(2) false. Adding the rules `ok(a). ok(b). ok(c) :- in(1,a).`
//! and the literal ok(I) to the element condition makes the conditions
//! depend on the heads, so the aggregate
//! becomes multi-pass and the guards do not prune: the heads for bag 2 are
//! derived, too, and the rules for p(2) are grounded, although bag(2) still
//! cannot be true.
//!
//! The translation of the output for the solver is done by the backend
//! (lib/output/src/backend.cc).
//! @{

//! Extensible ground representation of head aggregates.
//!
//! Elements can be added to this representation and it can be enqueued for
//! later propagation. Propagation adjust the stored bounds capturing an
//! interval of possible values the aggregate can take.
class AtomHdAggr {
  public:
    //! Initialize for the given aggregate function.
    explicit AtomHdAggr(AggregateFunction fun) : bound_{fun} {}

    //! Get the bound of the aggregate value.
    [[nodiscard]] auto bound() -> BoundAggr &;

    //! Check if the aggregate matches the guards.
    //!
    //! Only the relation of the given non-ground guards is accessed; the
    //! values for the terms are stored in the aggregate atom.
    auto propagate(GuardVec const &guards, Symbol const *vals) -> bool;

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
    //! Mark an already added element whose conditions changed.
    void update_elem(size_t idx);
    //! Get the already added elements whose conditions changed.
    [[nodiscard]] auto updated() const -> std::span<size_t const>;

    //! Get the unique id of the aggregate.
    [[nodiscard]] auto uid() const -> std::optional<size_t>;
    //! Set the unique id of the aggregate.
    void uid(size_t uid);

  private:
    std::vector<size_t> elems_;
    std::vector<size_t> updated_;
    BoundAggr bound_;
    size_t propagated_ = 0;
    size_t uid_ = invalid_offset;
    bool enqueued_ = false;
    bool matched_ = false;
};

//! The base capturing derived head aggregate atoms.
class BaseHdAggr : public BaseImpl<Symbol const *, BaseHdAggr> {
  public:
    using BaseImpl::contains;
    //! Map containing the atoms.
    using AtomMap = Util::ordered_map<Symbol const *, AtomHdAggr, Util::array_hash, Util::array_equal_to>;

    //! Construct an empty base.
    explicit BaseHdAggr(size_t size) : atoms_{0, Util::array_hash{size}, Util::array_equal_to{size}} {}

    //! Add an atom to the current generation.
    auto add(Symbol const *sym, AggregateFunction fun) -> std::pair<AtomMap::iterator, bool>;

    //! Get the number of derived atoms.
    [[nodiscard]] auto size() const -> size_t;

    //! Get the atom index of the given symbol.
    [[nodiscard]] auto index(Symbol const *sym) const -> size_t;
    //! Get the i-th atom in the base.
    [[nodiscard]] auto nth(size_t i) const -> AtomMap::const_iterator;
    //! Get the i-th atom in the base.
    [[nodiscard]] auto nth(size_t i) -> AtomMap::iterator;

    //! Get the underlying atom map.
    [[nodiscard]] auto atoms() -> AtomMap &;

  private:
    AtomMap atoms_;
};

class StmHdAggrElem;
class LitHdAggr;

//! State storing all necessary information to ground head aggregates.
class StateHdAggr : public State {
  public:
    //! Keys for aggregate elements storing their tuple and their aggregate index.
    //!
    //! The atom index is used to store all elements in one big hash table.
    class ElementKey {
      private:
        struct priv_tag {};

      public:
        //! Private constructor.
        ElementKey(priv_tag tag, EvalContext const &ctx, AggregateFunction fun, size_t atom_idx, StmHdAggrElem &elem,
                   bool &res);
        //! Prevent copying and moving.
        ElementKey(ElementKey const &other) = delete;
        //! Construct an element key evaluating the given tuple.
        [[nodiscard]] static auto construct(auto &mbr, EvalContext const &ctx, AggregateFunction fun, size_t atom_idx,
                                            StmHdAggrElem &elem) -> bool;

        //! Mark as fact.
        void mark_fact() const;
        //! Check if is fact.
        [[nodiscard]] auto fact() const -> bool;

        //! The number of elements in the tuple.
        [[nodiscard]] auto size() const -> size_t;
        //! Get the tuple.
        [[nodiscard]] auto span() const -> SymbolSpan;
        //! Compute a hash for the key.
        [[nodiscard]] auto hash() const -> size_t;
        //! Compare two element keys.
        friend auto operator==(ElementKey const &a, ElementKey const &b) -> bool;

      private:
        // Note that these two could be combined to save a little bit of memory.
        mutable size_t n_;
        size_t atom_idx_;
        // NOLINTBEGIN
        CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
        Symbol syms_[0];
        CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
        // NOLINTEND
    };

    //! A map from global variables (including the guards) to the aggregate representation.
    using AtomMap = BaseHdAggr::AtomMap;
    //! A map from tuples to their head atoms and conditions.
    //!
    //! Head atoms must be either true or symbolic atoms. We use \#sup to
    //! represent true. Whether an element is fact is stored in the key.
    using ElementMap = Util::ordered_map<ElementKey *, Util::small_vector<std::tuple<Symbol, size_t, size_t>, 1>>;

    //! Initialize an aggregate state.
    //!
    //! If the conditions of the elements are single pass, the heads of the
    //! elements are only derived once the guards can be satisfied.
    StateHdAggr(std::pmr::monotonic_buffer_resource &mbr, BaseVec bases, VariableVec global, GuardVec guards,
                AggregateFunction fun, size_t index, bool single_pass_body, bool single_pass_elems)
        : base_{global.size()}, global_{std::move(global)}, guards_{std::move(guards)}, bases_{std::move(bases)},
          mbr_{&mbr}, index_{index}, fun_{fun}, single_pass_body_{single_pass_body},
          single_pass_elems_{single_pass_elems} {}

    //! Get the global variables in the aggregate.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the non-ground guards of the aggregate.
    [[nodiscard]] auto guards() const -> GuardVec const &;
    //! Get the aggregate function.
    [[nodiscard]] auto fun() const -> AggregateFunction;
    //! Indicates that all necessary elements can be grounded in a single
    //! pass.
    [[nodiscard]] auto single_pass_body() const -> bool;
    //! Get the update index for the aggregate.
    [[nodiscard]] auto index() const -> size_t;
    //! Get the update indices for the heads of the elements.
    //!
    //! Unoptimized and intended for debug printing.
    [[nodiscard]] auto indices() const -> std::vector<size_t>;

    //! Enqueue aggregate element rules.
    void enqueue(Queue &queue);

    //! Propagate enqueued aggregates.
    void propagate(OutputStm &out, Queue &queue);

    //! Insert an aggregate atom.
    auto insert_atom(EvalContext const &ctx) -> std::optional<std::pair<AtomMap::iterator, bool>>;

    //! Insert an aggregate element.
    void insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmHdAggrElem &elem);

    //! Print a non-ground representation of the aggregate.
    void print(std::ostream &out, bool print_index) const;

    //! Output the aggregates referenced by rules.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;

    //! Return the base of the aggregate.
    [[nodiscard]] auto base() -> BaseHdAggr &;

  private:
    //! Enqueue an atom for propagation.
    void enqueue_(AtomMap::iterator it);

    //! Get the index of an aggregate atom.
    //!
    //! This index also captures not yet derived atoms.
    auto atom_index_(AtomMap::iterator it) -> size_t;
    //! Get the base of the given head atom.
    auto head_base_(Symbol sym) -> AtomBase &;
    //! Check if the given head atom is a fact.
    auto head_is_fact_(Symbol sym) -> bool;

    BaseHdAggr base_;
    ElementMap tuples_;
    VariableVec global_;
    GuardVec guards_;
    BaseVec bases_;
    std::vector<size_t> queue_;
    std::pmr::monotonic_buffer_resource *mbr_;
    AtomKeyAggr *atom_key_ = nullptr;
    size_t index_;
    AggregateFunction fun_;
    bool single_pass_body_;
    bool single_pass_elems_;
};

//! A statement deriving head aggregate atoms to trigger grounding of elements.
class StmHdAggr : public Stm {
  public:
    //! Construct the statement.
    StmHdAggr(StateHdAggr &state, Ground::ULitVec body, size_t priority, ProfileNodeInternal *profile)
        : state_{&state}, body_{std::move(body)}, priority_{priority}, profile_{profile} {}

  private:
    // Stm interface
    void do_print(std::ostream &out) const override;

    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return profile_; }

    StateHdAggr *state_;
    ULitVec body_;
    size_t priority_;
    ProfileNodeInternal *profile_;
};

//! Gather aggregate elements.
class StmHdAggrElem : public Stm {
  public:
    //! Construct the statement.
    //!
    //! The body must contain the given literal matching the aggregate atoms.
    StmHdAggrElem(StateHdAggr &state, std::optional<std::pair<UTerm, AtomBase *>> head, UTermVec tuple, ULitVec body,
                  LitHdAggr const &lit, ProfileNodeInternal *profile)
        : state_{&state}, head_{head ? std::move(head->first) : nullptr}, base_{head ? head->second : nullptr},
          tuple_{std::move(tuple)}, body_{std::move(body)}, lit_{&lit}, profile_{profile} {}

  private:
    friend class StateHdAggr;
    friend class StateHdAggr::ElementKey;

    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return profile_; }

    auto get_cond_(EvalContext const &ctx) -> std::pair<size_t, bool>;

    StateHdAggr *state_;
    StateHdAggr::ElementKey *elem_key_ = nullptr;
    UTerm head_;
    AtomBase *base_;
    UTermVec tuple_;
    ULitVec body_;
    LitHdAggr const *lit_;
    ProfileNodeInternal *profile_;
    bool logged_ = false;
};

//! Literal matching the aggregate atoms in the bodies of element statements.
class LitHdAggr : public Lit, private MatchAggr<StateHdAggr> {
  public:
    //! Construct the aggregate literal.
    explicit LitHdAggr(StateHdAggr &state) : MatchAggr{state} {}

    //! Get the index of the last matched atom.
    [[nodiscard]] auto offset() const -> size_t { return offset_; }

  private:
    void do_vars(VariableSet &vars, VarSelectMode mode) const override;

    [[nodiscard]] auto do_domain() const -> bool override;

    //! Returns true if the rule body is single-pass.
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

    size_t offset_ = invalid_offset;
};

//! @}

} // namespace CppClingo::Ground
