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
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/ordered_map.hh>
#include <clingo/util/small_vector.hh>

#include <memory_resource>
#include <ostream>

namespace CppClingo::Ground {

//! @addtogroup ground_disjunction
//!
//! A disjunction `H_1 : C_1; ...; H_n : C_n :- B.` derives some of the heads
//! H_i whose conditions C_i hold. Its variables are global if they also
//! occur in the body B; the disjunction is grounded once per assignment of
//! them, and in the code, it is called an atom. Plain elements have empty
//! conditions. Conditions must not depend positively on the heads of their
//! disjunction, which is checked before grounding.
//!
//! Control::build_hd_lit (lib/control/src/condlit.cc) grounds disjunctions
//! of plain atoms like normal rules (StmRule). Disjunctions with conditional
//! elements are grounded by the following statements over a
//! StateDisjunction:
//!
//! @code{.unparsed}
//! disj(G)   :- B.            (StmDisjunction)
//! elem(G,H) :- disj(G), C.   (StmDisjunctionElem, one per element)
//! @endcode
//!
//! where G are the global variables. This is the grounding of head
//! aggregates (see ground_hdaggr) without tuples and guards: StmDisjunction
//! has a lower priority than the element statements and outputs the rule of
//! the atom, each element collects the ids of its conditions, and after the
//! element statements of a generation, StateDisjunction::propagate derives
//! the heads of new elements. Elements with the same head are joined, which
//! is sound because conditions do not depend positively on the heads. An
//! element with a fact condition and a fact head makes its atom a fact:
//! then no further heads are derived and the atom is output as `#true`.
//! The atoms are output by StateDisjunction::output after each refined
//! component.
//!
//! **Example.** In the program
//!
//! @code{.unparsed}
//! p(1..2). q(2).
//! q(X) ; r(X,Y) : p(Y), Y < X ; s :- p(X).
//! @endcode
//!
//! X is global. For X=1, no element of r has a true condition, so the heads
//! q(1) and s are derived and the output is `q(1); s.` For X=2, the plain
//! element q(2) is a fact, so the disjunction is a fact: r(2,1) and s are
//! not derived for it, and the output is `#true.`
//!
//! The translation of the output for the solver is done by the backend
//! (lib/output/src/backend.cc).
//! @{

//! Extensible ground representation of disjunctions.
//!
//! Elements can be added to this representation and it can be enqueued for
//! later propagation, which derives the heads of its elements as long as the
//! disjunction is not a fact.
class AtomDisjunction : public AtomAggrElems {
  public:
    //! Check if the disjunction is a fact.
    [[nodiscard]] auto is_fact() const -> bool { return extra_(); }
    //! Mark the disjunction as fact.
    void mark_fact() { set_extra_(); }
    //! Enqueue the atom for propagation.
    auto enqueue() -> bool { return enqueue_(!todo().empty()); }
    //! Dequeue the atom after propagation.
    //!
    //! Also marks elements as propagated.
    void dequeue() { dequeue_(); }
};

//! The base capturing derived disjunction atoms.
using BaseDisjunction = BaseAtomMap<AtomDisjunction>;

class StmDisjunctionElem;
class LitDisjunction;

//! State storing all necessary information to ground disjunctions.
class StateDisjunction : public State {
  public:
    //! A map from global variables to the disjunction representation.
    using AtomMap = BaseDisjunction::AtomMap;
    //! A key consisting of a head atom and a disjunction atom index.
    using ElementKey = std::pair<Symbol, size_t>;
    //! A map from heads of disjunction atoms to the unique id of the head
    //! and the sorted condition ids.
    //!
    //! An empty vector of condition ids indicates a fact condition.
    using ElementMap = Util::ordered_map<ElementKey, std::pair<size_t, Util::small_vector<size_t>>>;

    //! Initialize a disjunction state.
    StateDisjunction(BaseVec bases, VariableVec global, size_t index, bool single_pass_body)
        : base_{global.size()}, global_{std::move(global)}, bases_{std::move(bases)}, index_{index},
          single_pass_body_{single_pass_body} {}

    //! Get the global variables in the disjunction.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Indicates that the rule body is single-pass.
    //!
    //! Then the disjunction atoms are matched without an update index.
    [[nodiscard]] auto single_pass_body() const -> bool;
    //! Get the update index for the disjunction.
    [[nodiscard]] auto index() const -> size_t;
    //! Get the update indices for the heads of the elements.
    //!
    //! Unoptimized and intended for debug printing.
    [[nodiscard]] auto indices() const -> std::vector<size_t>;

    //! Propagate enqueued disjunction atoms.
    void propagate(OutputStm &out, Queue &queue);

    //! Insert a disjunction atom.
    auto insert_atom(EvalContext const &ctx) -> AtomMap::iterator;

    //! Insert a disjunction element.
    void insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmDisjunctionElem &elem);

    //! Print a non-ground representation of the disjunction.
    void print(std::ostream &out, bool print_index) const;

    //! Output the disjunctions referenced by rules.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;

    //! Return the base of the disjunction.
    [[nodiscard]] auto base() -> BaseDisjunction &;

  private:
    //! Enqueue an atom for propagation.
    void enqueue_(AtomMap::iterator it);

    //! Get the index of a disjunction atom.
    auto atom_index_(AtomMap::iterator it) -> size_t;

    BaseDisjunction base_;
    ElementMap elems_;
    VariableVec global_;
    BaseVec bases_;
    std::vector<size_t> queue_;
    std::pmr::monotonic_buffer_resource mbr_;
    AtomKeyAggr *atom_key_ = nullptr;
    size_t index_;
    bool single_pass_body_;
};

//! A statement deriving disjunction atoms to trigger grounding of elements.
class StmDisjunction : public Stm {
  public:
    //! Construct the statement.
    StmDisjunction(StateDisjunction &state, Ground::ULitVec body, size_t priority, ProfileNodeInternal *node)
        : state_{&state}, body_{std::move(body)}, priority_{priority}, node_{node} {}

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
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateDisjunction *state_;
    ULitVec body_;
    size_t priority_;
    ProfileNodeInternal *node_;
};

//! Gather disjunction elements.
class StmDisjunctionElem : public Stm {
  public:
    //! Construct the statement.
    //!
    //! The body must contain the given literal matching the disjunction
    //! atoms. It is referenced to get the matched atom, so the body must not
    //! be copied.
    StmDisjunctionElem(StateDisjunction &state, UTerm head, AtomBase &base, ULitVec body, LitDisjunction const &lit,
                       ProfileNodeInternal *node)
        : state_{&state}, head_{std::move(head)}, base_{&base}, body_{std::move(body)}, lit_{&lit}, node_{node} {}

  private:
    friend class StateDisjunction;

    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateDisjunction *state_;
    UTerm head_;
    AtomBase *base_;
    ULitVec body_;
    LitDisjunction const *lit_;
    ProfileNodeInternal *node_;
};

//! Literal matching the disjunction atoms in the bodies of element statements.
class LitDisjunction : public Lit, private MatchAggr<StateDisjunction> {
  public:
    //! Construct the disjunction literal.
    explicit LitDisjunction(StateDisjunction &state) : MatchAggr{state} {}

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
