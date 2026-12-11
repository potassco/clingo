#pragma once

#include <clingo/ground/base.hh>
#include <clingo/ground/instantiator.hh>
#include <clingo/ground/literal.hh>
#include <clingo/ground/matcher.hh>
#include <clingo/ground/profile.hh>
#include <clingo/ground/statement.hh>
#include <clingo/ground/term.hh>
#include <clingo/ground/theory_term.hh>

#include <clingo/core/core.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/hash.hh>
#include <clingo/util/ordered_map.hh>
#include <clingo/util/small_vector.hh>

#include <memory_resource>

namespace CppClingo::Ground {

//! @addtogroup ground_theory
//!
//! A theory atom `&n(T) { E_1 : C_1; ...; E_k : C_k } op G` passes a set of
//! tuples E_i with conditions C_i, and optionally a guard, to a theory. Its
//! global variables are those of the name and the guard and the variables of
//! the elements that also occur in the rule body; the atom is grounded once
//! per assignment of them, and in the code, it is called an atom. Theory
//! atoms derive no atoms and are never simplified: a body atom always
//! matches, and a head atom is output whenever its body holds.
//!
//! Control::build_hd_lit and Control::build_bd_lit
//! (lib/control/src/theory.cc) ground a theory atom by the following
//! statements over a StateTheory:
//!
//! @code{.unparsed}
//! H    :- B, atom(G).          (LitBdTheory in the body of the rule)
//! atom(G) :- B.                (StmHdTheory for head atoms)
//! elem(G,E) :- C, atom(G).     (StmTheoryElement, one per element)
//! @endcode
//!
//! where G are the global variables. Outputting the literal or the head
//! inserts the atom into the BaseTheory. The element statements are not
//! grounded with the rules: StateTheory::output grounds them in a queue of
//! their own once the whole component is grounded (output_last), so the
//! conditions are evaluated against complete atoms like stratified
//! conditions. LitMatchTheory binds the global variables of an element to an
//! atom and provides its index. Unlike for aggregates, the pairs of tuple and
//! condition are kept as they are: duplicate conditions of a tuple are
//! dropped, but a fact condition does not absorb the others, because
//! theories receive every pair.
//!
//! **Example.** In the program
//!
//! @code{.unparsed}
//! p(1..2). { q(1..2) }.
//! s(Y) :- p(Y), &a(Y) { X : p(X), not q(X); Y }.
//! @endcode
//!
//! Y is global. The element `X : p(X), not q(X)` gives the pairs
//! `1: not q(1)` and `2: not q(2)` for both atoms, and the element `Y` gives
//! the unconditional `1` for Y=1 and `2` for Y=2. Both are kept for the
//! same tuple:
//!
//! @code{.unparsed}
//! s(1) :- &a(1) { 1: not q(1); 1; 2: not q(2) }.
//! s(2) :- &a(2) { 1: not q(1); 2: not q(2); 2 }.
//! @endcode
//! @{

//! The right-hand-side of a theory atom.
using TheoryRGuard = std::optional<std::pair<String, UTheoryTerm>>;

//! Extensible ground representation for theory atoms.
class AtomTheory {
  public:
    //! Default construct the atom with an empty set of elements.
    AtomTheory(Symbol name, std::optional<size_t> rhs) : name_{name}, rhs_{rhs ? *rhs : invalid_offset} {}

    //! Add a new element.
    void add_elem(size_t idx);
    //! Get the theory atom's elements.
    [[nodiscard]] auto elems() const -> std::span<size_t const>;

    //! Get the unique id of the theory atom.
    [[nodiscard]] auto uid() const -> std::optional<size_t>;
    //! Set the unique id of the theory atom.
    void uid(size_t uid);

    //! Get the name of the atom.
    [[nodiscard]] auto name() const -> Symbol { return name_; }

    //! Get the right hand side theory term index.
    [[nodiscard]] auto rhs() const -> std::optional<size_t> {
        if (rhs_ != invalid_offset) {
            return rhs_;
        }
        return std::nullopt;
    }

  private:
    Util::small_vector<size_t> elems_;
    Symbol name_;
    size_t uid_ = invalid_offset;
    size_t rhs_;
};

//! The base capturing theory atoms encountered during grounding.
using BaseTheory = BaseAtomMap<AtomTheory>;

//! State storing all necessary information to ground theory atoms.
class StateTheory : public Ground::State {
  public:
    //! Keys for theory atom elements storing their output tuple and the index
    //! of their atom.
    //!
    //! The atom index is used to store the elements of all atoms in one map.
    class ElementKey {
      private:
        struct priv_tag {};

      public:
        //! Constructor.
        ElementKey(priv_tag tag, EvalContext const &ctx, OutputTheory &out, size_t atom_idx,
                   UTheoryTermVec const &terms);
        //! Prevent copying and moving.
        ElementKey(ElementKey const &other) = delete;
        //! Construct an element key evaluating the given tuple.
        static void construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx, OutputTheory &out,
                              size_t atom_idx, UTheoryTermVec const &terms, ElementKey *&target);

        //! Get the size of the tuple.
        [[nodiscard]] auto size() const -> size_t;
        //! Get the tuple.
        [[nodiscard]] auto span() const -> std::span<size_t const>;
        //! Compute a hash for the key.
        [[nodiscard]] auto hash() const -> size_t;
        //! Compare to element keys.
        friend auto operator==(ElementKey const &a, ElementKey const &b) -> bool;

      private:
        size_t n_;
        size_t atom_idx_;
        // NOLINTBEGIN
        CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
        size_t syms_[0];
        CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
        // NOLINTEND
    };

    //! Map containing the atoms.
    using AtomMap = BaseTheory::AtomMap;
    //! Map from the elements of theory atoms to the sorted ids of their
    //! conditions.
    using ElementMap = Util::ordered_map<ElementKey *, Util::small_vector<size_t>>;

    //! Construct the state.
    StateTheory(std::pmr::monotonic_buffer_resource &mbr, VariableVec global, UTerm name, TheoryRGuard guard,
                OutputTheory::AtomType type)
        : base_{global.size()}, lin_mbr_{&mbr}, global_{std::move(global)}, name_{std::move(name)},
          guard_{std::move(guard)}, type_{type} {}

    //! Insert a theory atom.
    //!
    //! Assumes that the assignment binds the global variables of the atom.
    auto insert_atom(Symbol name, std::optional<size_t> rhs, Assignment &ass) -> std::pair<AtomMap::iterator, bool>;
    //! Insert an element of the atom at the given index.
    //!
    //! Assumes that the assignment binds the global and local variables of
    //! the element. Each condition of an element is stored once.
    //!
    //! Unlike for aggregates, a fact condition does not absorb the other
    //! conditions of an element: theories receive every pair of tuple and
    //! condition.
    void insert_elem(EvalContext const &ctx, size_t atom_idx, UTheoryTermVec const &tuple, ElementKey *&elem_key,
                     std::span<ULit const> cond);
    //! Print a debug representation of the theory atom.
    void print(std::ostream &out);
    //! Output all previously output theory atoms.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Element conditions are evaluated as if they were stratified, which
    //! requires that the atoms of all refined components are complete.
    [[nodiscard]] auto output_last() const -> bool override { return true; }
    //! Get the global variables of the theory atom.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the name of the theory atom.
    [[nodiscard]] auto name() const -> UTerm const &;
    //! Get the guard of the theory atom.
    [[nodiscard]] auto guard() const -> TheoryRGuard const &;
    //! Get the associated base.
    [[nodiscard]] auto base() -> BaseTheory &;
    //! Set the theory elements.
    void elems(UStmVec elems);

  private:
    BaseTheory base_;
    ElementMap tuples_;
    std::pmr::monotonic_buffer_resource mbr_;
    std::pmr::monotonic_buffer_resource *lin_mbr_;
    VariableVec global_;
    UTerm name_;
    TheoryRGuard guard_;
    UStmVec elems_;
    Symbol *atom_key_ = nullptr;
    OutputTheory::AtomType type_;
};

//! A term like object used to match theory atoms.
class MatchTheory {
  public:
    //! The key to match against.
    using Key = Symbol const *;

    //! Construct the matcher.
    explicit MatchTheory(StateTheory &state) : state_{&state} { eval_.reserve(state_->global().size()); }

    //! Get the variables of the matcher.
    [[nodiscard]] auto vars() const -> VariableSet;

    //! Get the signature of the matcher.
    [[nodiscard]] auto signature(VariableSet const &bound, VariableSet const &bind) const -> VariableVec;

    //! Match a span of symbols representing an atom or element with the assignment.
    [[nodiscard]] auto match(EvalContext const &ctx, Symbol const *sym) const -> bool;

    //! Evaluate w.r.t. the given assignment and return a span representing an atom or element.
    [[nodiscard]] auto eval(EvalContext const &ctx) const -> std::optional<Symbol const *>;

    //! Print a string representation of the matcher.
    friend auto operator<<(std::ostream &out, MatchTheory const &m) -> std::ostream &;

    //! Get the associated state.
    [[nodiscard]] auto state() const -> StateTheory &;

  private:
    std::vector<Symbol> mutable eval_;
    StateTheory *state_;
};

//! Literal binding the global variables of an element to those of a theory
//! atom.
class LitMatchTheory : public Lit, private MatchTheory {
  public:
    //! Construct the matcher.
    explicit LitMatchTheory(StateTheory &state) : MatchTheory{state} {}

    //! Get the index of the last matched atom.
    [[nodiscard]] auto offset() const -> size_t { return offset_; }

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

    size_t offset_ = invalid_offset;
};

//! Gather theory atom elements.
class StmTheoryElement : public Stm {
  public:
    //! Construct the statement.
    //!
    //! The literal must be the last literal of the body; it binds the global
    //! variables and provides the index of the matched atom.
    StmTheoryElement(StateTheory &state, UTheoryTermVec tuple, ULitVec body, LitMatchTheory const &lit,
                     ProfileNodeInternal *node)
        : state_{&state}, tuple_{std::move(tuple)}, body_{std::move(body)}, lit_{&lit}, node_{node} {}

  private:
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;
    void do_init([[maybe_unused]] size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateTheory *state_;
    StateTheory::ElementKey *elem_key_ = nullptr;
    UTheoryTermVec tuple_;
    ULitVec body_;
    LitMatchTheory const *lit_;
    ProfileNodeInternal *node_;
};

//! Literal for a theory atom in a rule body.
class LitBdTheory : public Lit {
  public:
    //! Construct the matcher.
    LitBdTheory(StateTheory &state, Sign sign) : state_{&state}, sign_{sign} {}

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

    StateTheory *state_;
    Symbol name_;
    Sign sign_;
};

//! Ground a rule with a theory atom in the head.
class StmHdTheory : public Stm {
  public:
    //! Construct the statement.
    StmHdTheory(StateTheory &state, ULitVec body, ProfileNodeInternal *node)
        : state_{&state}, body_{std::move(body)}, node_{node} {}

  private:
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;
    void do_init([[maybe_unused]] size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateTheory *state_;
    ULitVec body_;
    ProfileNodeInternal *node_;
};

//! @}

} // namespace CppClingo::Ground
