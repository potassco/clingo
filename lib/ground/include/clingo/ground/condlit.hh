#pragma once

#include <clingo/ground/base.hh>
#include <clingo/ground/instantiator.hh>
#include <clingo/ground/literal.hh>
#include <clingo/ground/matcher.hh>
#include <clingo/ground/profile.hh>
#include <clingo/ground/statement.hh>

#include <clingo/core/core.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/hash.hh>
#include <clingo/util/ordered_map.hh>

#include <algorithm>
#include <memory_resource>
#include <span>

namespace CppClingo::Ground {

//! @addtogroup ground_bdcondlit
//!
//! A body conditional literal `C : P` holds if the conclusion `C` holds for
//! every instance of the premise `P`. Its variables are global if they also
//! occur in the rest of the rule body and local otherwise. A conditional
//! literal is grounded once per assignment of its global variables, and each
//! assignment of its local variables that satisfies the premise gives one
//! element. In the code, a conditional literal for one assignment of the
//! global variables is called an atom.
//!
//! Control::build_bd_lit (lib/control/src/condlit.cc) decides how a literal
//! is grounded. A premise or conclusion is single-pass if it does not depend
//! positively on the component of the rule. A single-pass conclusion is
//! shifted into the premise: `C : P` becomes `#false : P, not C`, which
//! removes the conclusion. The elements of literals without a conclusion
//! (also those written with `#false`) are complete once their premise is
//! grounded, while the remaining ones have to wait for their conclusions.
//!
//! **Single-pass literals.** If premise and conclusion are single-pass, the
//! rule body contains a LitCondLitStrat. When the global variables are bound,
//! it grounds the premise with a nested Instantiator, whose variables bound
//! by the rule are taken from the enclosing assignment. StateCondLitStrat
//! keeps per atom only the ids of the non-fact premises: an element whose
//! premise is a fact makes the atom false, which stops the nested
//! instantiation and fails the body, and an atom without elements is a fact.
//! The atom is defined in the output the first time a rule instance outputs
//! it; afterward only its id is kept to reuse it.
//!
//! **Multi-pass literals.** Otherwise, the rule `H :- B1, C : P, B2` is
//! grounded by helper statements (StmCondLit) and helper literals
//! (LitCondLit) over a StateCondLit, with increasing priorities, so that each
//! level is complete before the next one starts in the same generation:
//!
//! @code{.unparsed}
//! empty(G)        :- B1.                 (atoms encountered)
//! premise(G,L)    :- empty(G), P.        (elements)
//! conclusion(G,L) :- premise(G,L), C.    (only with a conclusion)
//! H               :- B1, clit(G), B2.    (the rule itself)
//! @endcode
//!
//! where G are the global and L the local variables. The empty base contains
//! all atoms, the premise base all elements (both are views on the maps of
//! the state), and the base of clit only atoms that have been propagated.
//! An element is blocked while its premise is a fact and its conclusion has
//! not been derived: the atom would be false if it never is. Each atom
//! counts its blocked elements and is propagated once the count drops to
//! zero; a conclusion unblocks its element. Without a conclusion, a blocked
//! element can never be unblocked, and the atom is marked false right away.
//! Grounding is monotonic: once an atom has been propagated, it is never
//! retracted, and rules may already have matched it. Elements arriving
//! later (recursive premises) are still added. Without a conclusion, a false
//! element marks the atom false even then: it replaces all other elements,
//! which makes the output of the atom false, and no further elements are
//! gathered. With a conclusion, a late element with a fact premise whose
//! conclusion is never derived also makes the output false, but the other
//! elements are kept. For the same reason, an atom can only be a fact if
//! its premise is single-pass. The atoms are output by StateCondLit::output
//! after each refined component, each element with its premise and, if
//! derived, its conclusion.
//!
//! **Example.** In the program
//!
//! @code{.unparsed}
//! d(1..3). q(1,1). q(1,2). q(2,3).
//! { r(2,3) }.
//! p(X,Y) :- r(X,Y).
//! p(X,Y) :- q(X,Y), h(X), X = 1.
//! h(X) :- d(X), p(X,Y) : q(X,Y).
//! @endcode
//!
//! X is global and Y local. The conclusion p(X,Y) depends on h(X), so it is
//! multi-pass, while the premise q(X,Y) is single-pass. Grounding finds the
//! atoms for X=1,2,3 via d(X) and the elements p(1,1) : q(1,1),
//! p(1,2) : q(1,2), and p(2,3) : q(2,3). All premises are facts, so all
//! elements are blocked:
//! - Atom X=3 has no elements; it is propagated right away and is a fact,
//!   so the rule gives the fact h(3).
//! - Atom X=2 is unblocked once conclusion p(2,3) is derived by the choice
//!   over r(2,3). It is not a fact, so the output is `h(2) :- p(2,3): .`.
//! - Atom X=1 stays blocked because p(1,1) and p(1,2) can only be derived
//!   from h(1) itself. It is never propagated and h(1) is never derived.
//!
//! Without the second rule for p, the conclusion is single-pass and shifted.
//! The literal is grounded by nested instantiations, the element for X=1 has
//! the fact premise `not p(1,1)`, so that atom is false, and the output
//! becomes `h(3).` and `h(2) :- #false: not p(2,3).`.
//!
//! The translation of the output for the solver, including the cycle
//! handling of recursive conclusions, is done by the backend
//! (lib/output/src/backend.cc).
//! @{

//! The type of the literals involved in grounding conditional literals.
enum class LitCondLitType : uint8_t {
    empty = 0,   //!< Literals encountered during grounding.
    premise = 1, //!< Premises encountered during grounding.
    lit = 2,     //!< Conditional literals derived during grounding.
};
//! Print the type of a conditional literal grounding literal.
auto operator<<(std::ostream &out, LitCondLitType type) -> std::ostream &;

//! Capture (the state of) an element of a conditional literal.
//!
//! An element consists of a premise and possibly a conclusion, which is set
//! once it has been derived. Elements of conditional literals without
//! conclusions never get one.
class StateCondLitElem {
  public:
    //! Initialize the element.
    StateCondLitElem(size_t premise, bool premise_is_fact) : premise_{premise}, premise_is_fact_{premise_is_fact} {}
    //! Set the conclusion of the element once it has been derived.
    void set_conclusion(size_t conclusion, bool fact) {
        assert(conclusion_ == invalid_offset);
        conclusion_ = conclusion;
        conclusion_is_fact_ = fact;
    }
    //! Check if the element is true, i.e., its conclusion is a fact.
    [[nodiscard]] auto is_fact() const -> bool { return conclusion_is_fact_; }
    //! Check if the element is blocked.
    //!
    //! An element is blocked if its premise is a fact and its conclusion has
    //! not been derived (yet).
    [[nodiscard]] auto is_blocked() const -> bool { return premise_is_fact_ && conclusion_ == invalid_offset; }

    //! Get the premise of the element.
    [[nodiscard]] auto premise() const -> size_t { return premise_; }
    //! Get the conclusion of the element if it has been derived.
    [[nodiscard]] auto conclusion() const -> std::optional<size_t> {
        return conclusion_ != invalid_offset ? std::make_optional(conclusion_) : std::nullopt;
    }

  private:
    size_t premise_;
    size_t conclusion_ = invalid_offset;
    bool premise_is_fact_;
    bool conclusion_is_fact_ = false;
};

//! Hash for the keys of conditional literal elements.
//!
//! A key consists of an atom index followed by the values of the local
//! variables. The number of local variables is fixed.
//!
//! NOTE: The index is stored as the representation of a symbol, which is not
//! a valid symbol and must not be hashed like one.
class CondLitElemHash {
  public:
    //! Initialize with the size of the keys including the index.
    explicit CondLitElemHash(size_t size) : size_{size} {}
    //! Get the hash of the key.
    auto operator()(Symbol const *key) const -> size_t {
        auto syms = std::span{key, size_};
        return Util::hash_combine(Util::value_hash(Symbol::to_rep(syms.front())), Util::value_hash(syms.subspan(1)));
    }

  private:
    size_t size_;
};

//! Equality for the keys of conditional literal elements.
//!
//! Like CondLitElemHash, this compares the index at the front of a key by its
//! representation and only the remaining values as symbols.
class CondLitElemEqual {
  public:
    //! Initialize with the size of the keys including the index.
    explicit CondLitElemEqual(size_t size) : size_{size} {}
    //! Compare two keys.
    auto operator()(Symbol const *a, Symbol const *b) const -> bool {
        auto as = std::span{a, size_};
        auto bs = std::span{b, size_};
        return Symbol::to_rep(as.front()) == Symbol::to_rep(bs.front()) &&
               std::ranges::equal(as.subspan(1), bs.subspan(1));
    }

  private:
    size_t size_;
};

//! A map from an atom + local variables to an element of a conditional literal.
using MapElemCondLit = Util::ordered_map<Symbol const *, StateCondLitElem, CondLitElemHash, CondLitElemEqual>;

//! Capture (the state of) a conditional literal.
//!
//! This is referred to as atom in the code.
class AtomCondLit {
  public:
    AtomCondLit() = default;
    //! Add an element with the given index to the atom.
    //!
    //! A false element, i.e., a blocked element that can never be unblocked,
    //! marks the atom as false and replaces all other elements. If the atom
    //! has already been propagated, it stays propagated and its output
    //! becomes false.
    void add_elem(size_t index, bool blocked, bool is_false);
    //! Mark one of the blocked elements as no longer blocked.
    //!
    //! Returns true if the atom has to be enqueued for propagation.
    [[nodiscard]] auto unblock() -> bool;
    //! Enqueue the atom for propagation.
    //!
    //! Atoms that are already enqueued or have already been propagated are
    //! not enqueued, and neither are atoms with blocked elements or false
    //! atoms.
    [[nodiscard]] auto enqueue() -> bool;
    //! Dequeue a previously enqueued atom.
    //!
    //! Returns true if no element of the atom is blocked, in which case the
    //! atom has to be added to the base of propagated atoms.
    [[nodiscard]] auto propagate() -> bool;
    //! Check if all elements of the atom are facts.
    [[nodiscard]] auto is_fact(MapElemCondLit const &elems) const -> bool;
    //! Check if the atom has been marked false.
    [[nodiscard]] auto is_false() const -> bool { return false_ != 0; }
    //! Check if the atom has been propagated.
    [[nodiscard]] auto is_propagated() const -> bool { return offset_ > 0; }
    //! Mark the atom as propagated setting its index in the base of propagated atoms.
    void set_offset(size_t offset) { offset_ = offset + 1; }
    //! The index of the atom in the base of propagated atoms.
    //!
    //! Only valid if the atom has been propagated.
    [[nodiscard]] auto offset() const -> size_t {
        assert(is_propagated());
        return offset_ - 1;
    }

    //! Get the unique id of the atom.
    //!
    //! This id is used by the output to uniquely identify conditional literals.
    [[nodiscard]] auto uid() const -> std::optional<size_t> {
        return uid_ != invalid_offset ? std::make_optional(uid_) : std::nullopt;
    }
    //! Set the unique id of the atom.
    void uid(size_t uid) {
        assert(uid_ == invalid_offset || uid_ == uid);
        uid_ = uid;
    }
    //! Get the elements of the conditional literal.
    [[nodiscard]] auto elems() const -> std::span<size_t const> { return elems_; }

  private:
    std::vector<size_t> elems_;
    uint64_t blocked_ : 62 = 0;
    uint64_t enqueued_ : 1 = 0;
    uint64_t false_ : 1 = 0;
    size_t uid_ = invalid_offset;
    size_t offset_ = 0;
};
//! A map from the global variables to a conditional literal.
using MapAtomCondLit = Util::ordered_map<Symbol const *, AtomCondLit, Util::array_hash, Util::array_equal_to>;

//! A base providing a view on all entries of an ordered map.
//!
//! The entries are managed externally and appended to the map, so their
//! positions in the map are their indices in the base.
template <class Map> class BaseCondLitView : public BaseImpl<Symbol const *, BaseCondLitView<Map>> {
  public:
    //! Key to identify entries.
    using Key = Symbol const *;

    //! Construct the base.
    explicit BaseCondLitView(Map &map) : map_{&map} {}

    //! Map a key to its index in the base.
    [[nodiscard]] auto index(Key const &key) const -> size_t { return std::distance(map_->begin(), map_->find(key)); }
    //! Get the number of entries in the base.
    [[nodiscard]] auto size() const -> size_t { return map_->size(); }

    //! Get the n-th entry in the base.
    [[nodiscard]] auto nth(size_t i) const -> Map::const_iterator { return map_->nth(i); }
    //! Get the n-th entry in the base.
    [[nodiscard]] auto nth(size_t i) -> Map::iterator { return map_->nth(i); }

  private:
    Map *map_;
};

//! A base for all conditional literals encountered during grounding.
using BaseCondLitEmpty = BaseCondLitView<MapAtomCondLit>;
//! A base for all elements of conditional literals.
using BaseCondLitPremise = BaseCondLitView<MapElemCondLit>;

//! A base for conditional literals.
class BaseCondLit : public BaseImpl<Symbol const *, BaseCondLit> {
  public:
    //! Construct the base.
    //!
    //! The given atoms form the base. They are managed externally and the
    //! base just provides a view on them. Atoms must be explicitly added
    //! to the view using the add method.
    explicit BaseCondLit(MapAtomCondLit &atoms) : atoms_{&atoms} {}

    //! Add a propagated atom to the base.
    void add(MapAtomCondLit::iterator it) {
        it.value().set_offset(base_.size());
        base_.emplace_back(std::distance(atoms_->begin(), it));
    }

    //! Map a key to its index in the base.
    [[nodiscard]] auto index(Key const &key) const -> size_t {
        if (auto it = atoms_->find(key); it != atoms_->end() && it->second.is_propagated()) {
            return it->second.offset();
        }
        return size();
    }
    //! Get the number of atoms in the base.
    [[nodiscard]] auto size() const -> size_t { return base_.size(); }

    //! Get the n-th atom in the base.
    [[nodiscard]] auto nth(size_t i) const -> MapAtomCondLit::const_iterator { return atoms_->nth(base_[i]); }
    //! Get the n-th atom in the base.
    [[nodiscard]] auto nth(size_t i) -> MapAtomCondLit::iterator { return atoms_->nth(base_[i]); }

  private:
    MapAtomCondLit *atoms_;
    std::vector<size_t> base_;
};

//! State to capture a set of multi-pass conditional literals.
//!
//! A conditional literal is multi-pass if its premise or conclusion is
//! recursive. Single-pass conditional literals use StateCondLitStrat.
class StateCondLit : public State {
  public:
    //! Construct an empty state.
    StateCondLit(VariableVec local, VariableVec global, size_t index, bool has_conclusion, bool sp_premise, bool domain)
        : local_{std::move(local)}, global_{std::move(global)},
          atoms_{0, Util::array_hash{global_.size()}, Util::array_equal_to{global_.size()}},
          elems_{0, CondLitElemHash{local_.size() + 1}, CondLitElemEqual{local_.size() + 1}}, base_empty_{atoms_},
          base_premise_{elems_}, base_lit_{atoms_}, index_{index}, has_conclusion_{has_conclusion},
          sp_premise_{sp_premise}, domain_{domain} {
        // NOTE: the premise or the conclusion is multi-pass
        assert(index_ != stratified_index);
        temp_syms_.reserve(std::max(global_.size(), local_.size() + 1));
    }

    //! Get the variables occurring in the conditional literal.
    void vars(VariableSet &res, bool all) const;

    //! Get the variables occurring in the conditional literal.
    [[nodiscard]] auto vars(bool all) const -> VariableSet;

    //! Get the global variables of the literal.
    [[nodiscard]] auto global() const -> VariableVec const &;

    //! Get the local variables of the literal.
    [[nodiscard]] auto local() const -> VariableVec const &;

    //! Get the update index of the conditional literal.
    [[nodiscard]] auto index() const -> size_t;

    //! Add a new cond lit atom.
    void add_empty(Assignment const &ass);

    //! Add a new cond lit element with the given premise.
    void add_premise(EvalContext const &ctx, ULitVec const &premise);

    //! Add a conclusion to an element.
    void add_conclusion(Assignment const &ass, MapAtomCondLit::iterator it, size_t conclusion, bool fact);

    //! Propagate enqueued conditional literals whose elements are not blocked.
    [[nodiscard]] auto propagate() -> bool;

    //! Return true if all contained literals are domain.
    [[nodiscard]] auto domain() const -> bool;
    //! Return true if the conditional literal has a (multi-pass) conclusion.
    [[nodiscard]] auto has_conclusion() const -> bool;

    //! Get the base containing all conditional literals encountered during grounding.
    [[nodiscard]] auto base_empty() -> BaseCondLitEmpty &;
    //! Get the base containing all premises of conditional literals.
    [[nodiscard]] auto base_premise() -> BaseCondLitPremise &;
    //! Get the base containing all conditional literals that have been derived.
    //!
    //! This is a subset of the empty base.
    [[nodiscard]] auto base_lit() -> BaseCondLit &;

    //! Find an atom given an assignment and return an iterator to it.
    //!
    //! Assumes that all global variables are bound.
    //! Returns an end iterator if the atom does not exist.
    [[nodiscard]] auto atom_find(Assignment const &ass) -> MapAtomCondLit::iterator;

    //! Find an atom given an assignment and return its index.
    //!
    //! Assumes that all global variables are bound.
    [[nodiscard]] auto atom_index(Assignment const &ass) -> std::optional<size_t>;

    //! Turn an iterator into an atom index.
    [[nodiscard]] auto atom_index(MapAtomCondLit::const_iterator it) const -> size_t;

    //! Turn an atom index into an iterator.
    [[nodiscard]] auto atom_nth(size_t index) -> MapAtomCondLit::iterator;

    //! Check if the given atom is a fact.
    //!
    //! This is the case if all elements of the atom are facts and the premise
    //! is single-pass. With a single-pass premise, all elements of an atom are
    //! grounded in the generation the atom is first encountered. With a
    //! multi-pass premise, further elements might be added after the atom has
    //! been output, so the atom is never a fact.
    [[nodiscard]] auto atom_is_fact(MapAtomCondLit::iterator it) -> bool;

    //! Get an iterator to an element given an assignment.
    //!
    //! Assumes that the given atom iterator points to a valid atom and all
    //! local and global variables are bound. Returns an end iterator if the
    //! element does not exist.
    [[nodiscard]] auto elem_find(Assignment const &ass, MapAtomCondLit::iterator it) -> MapElemCondLit::iterator;

    //! Output the now complete conditional literal.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Mark the symbols held by the state.
    void mark(SymbolCollector &gc) const override;

  private:
    VariableVec local_;
    VariableVec global_;
    std::vector<Symbol> mutable temp_syms_;
    // NOTE: the keys of atoms and elements live as long as the state
    std::pmr::monotonic_buffer_resource mbr_;
    Symbol *syms_atom_ = nullptr;
    MapAtomCondLit atoms_;
    MapElemCondLit elems_;
    std::vector<size_t> propagate_;
    BaseCondLitEmpty base_empty_;
    BaseCondLitPremise base_premise_;
    BaseCondLit base_lit_;
    size_t index_;
    bool has_conclusion_;
    bool sp_premise_;
    bool domain_;
};

//! A term like object used to match conditional literals and their elements.
class MatchCondLit {
  public:
    //! The key to match against.
    using Key = Symbol const *;

    //! Construct the matcher.
    MatchCondLit(StateCondLit &state, LitCondLitType type) : state_{&state}, type_{type} {
        eval_.reserve(type_ == LitCondLitType::premise ? state_->local().size() + 1 : state_->global().size());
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
    friend auto operator<<(std::ostream &out, MatchCondLit const &m) -> std::ostream &;

    //! Get the associated state.
    [[nodiscard]] auto state() const -> StateCondLit &;
    //! Get the type of the matcher.
    [[nodiscard]] auto type() const -> LitCondLitType;

  private:
    //! Bind the given variables to the given symbols.
    static void match_(Assignment &ass, Symbol const *sym, VariableVec const &vars);

    std::vector<Symbol> mutable eval_;
    StateCondLit *state_;
    LitCondLitType type_;
};

//! Helper literals to ground conditional literals.
class LitCondLit : public Lit, private MatchCondLit {
  public:
    //! Construct the literal.
    LitCondLit(LitCondLitType type, StateCondLit &state, size_t index) : MatchCondLit{state, type}, index_{index} {}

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
    [[nodiscard]] auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;
    [[nodiscard]] auto do_copy() const -> ULit override;
    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;

    size_t index_;
    size_t offset_ = invalid_offset;
};

//! The state of a single-pass conditional literal for one assignment of its
//! global variables.
//!
//! Single-pass conditional literals have no conclusion because it is shifted
//! into the premise. Thus, an element is false if its premise is a fact and
//! the literal is a fact if it has no elements.
//!
//! The literal is defined when it is output for the first time. Afterward,
//! only its unique id is kept.
class AtomCondLitStrat {
  public:
    //! Add an element whose premise is not a fact.
    void add_elem(size_t premise) { premises_.emplace_back(premise); }
    //! Mark the literal as false.
    void set_false() {
        false_ = true;
        premises_ = {};
    }
    //! Check if the literal is false.
    [[nodiscard]] auto is_false() const -> bool { return false_; }
    //! Check if the literal is a fact.
    [[nodiscard]] auto is_fact() const -> bool { return !false_ && uid_ == invalid_offset && premises_.empty(); }
    //! Get the premises of the elements.
    [[nodiscard]] auto premises() const -> std::span<size_t const> { return premises_; }
    //! Get the unique id of the literal.
    //!
    //! This id is used by the output to uniquely identify conditional literals.
    [[nodiscard]] auto uid() const -> std::optional<size_t> {
        return uid_ != invalid_offset ? std::make_optional(uid_) : std::nullopt;
    }
    //! Mark the literal as defined with the given unique id.
    //!
    //! This releases the premises.
    void define(size_t uid) {
        assert(uid_ == invalid_offset && !false_);
        uid_ = uid;
        premises_ = {};
    }

  private:
    std::vector<size_t> premises_;
    size_t uid_ = invalid_offset;
    bool false_ = false;
};

//! State to capture a set of single-pass conditional literals.
//!
//! The condition of a literal is grounded once per assignment of the global
//! variables by a nested instantiation.
class StateCondLitStrat : public State {
  public:
    //! Construct an empty state.
    StateCondLitStrat(VariableVec local, VariableVec global, bool domain)
        : local_{std::move(local)}, global_{std::move(global)},
          atoms_{0, Util::array_hash{global_.size()}, Util::array_equal_to{global_.size()}}, domain_{domain} {}

    //! Get the global variables of the literal.
    [[nodiscard]] auto global() const -> VariableVec const &;
    //! Get the local variables of the literal.
    [[nodiscard]] auto local() const -> VariableVec const &;
    //! Return true if all contained literals are domain.
    [[nodiscard]] auto domain() const -> bool;

    //! Add the literal for the global variables in the assignment and make
    //! it the current one.
    //!
    //! Returns true if the literal has not been added before.
    [[nodiscard]] auto add(Assignment const &ass) -> bool;
    //! Get the index of the current literal.
    [[nodiscard]] auto current() const -> size_t;
    //! Get the literal with the given index.
    [[nodiscard]] auto atom(size_t index) const -> AtomCondLitStrat const &;
    //! Add an element with the given premise to the current literal.
    //!
    //! Returns false if the literal is false afterward.
    [[nodiscard]] auto add_premise(EvalContext const &ctx, std::span<ULit const> premise) -> bool;
    //! Output the literal with the given index.
    //!
    //! The literal is defined when it is output for the first time. Returns
    //! false if the literal is a fact.
    [[nodiscard]] auto output_lit(EvalContext const &ctx, size_t index, OutputLit &out) -> bool;

    //! Nothing to output because literals are defined when they are output.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;
    //! Mark the symbols held by the state.
    void mark(SymbolCollector &gc) const override;

  private:
    using AtomMap = Util::ordered_map<Symbol const *, AtomCondLitStrat, Util::array_hash, Util::array_equal_to>;

    // NOTE: the keys of the literals live as long as the state
    std::pmr::monotonic_buffer_resource mbr_;
    VariableVec local_;
    VariableVec global_;
    Symbol *syms_atom_ = nullptr;
    AtomMap atoms_;
    std::vector<OutputStm::CondLit> elems_;
    size_t current_ = 0;
    bool domain_;
};

//! Helper literal to ground stratified conditional literals.
class LitCondLitStrat : public Lit, private InstanceCallback {
  public:
    //! Construct the literal.
    LitCondLitStrat(StateCondLitStrat &state, ULitVec premise, ProfileNodeInternal *node)
        : state_{&state}, premise_{std::move(premise)}, node_{node} {}

  private:
    // lit interface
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
    [[nodiscard]] auto do_output(EvalContext const &ctx, OutputLit &out) const -> bool override;
    [[nodiscard]] auto do_copy() const -> ULit override;
    [[nodiscard]] auto do_hash() const -> size_t override;
    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    // cb interface
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    void do_print_head(std::ostream &out) const override;

    StateCondLitStrat *state_;
    ULitVec premise_;
    ProfileNodeInternal *node_;
    size_t offset_ = invalid_offset;
};

//! Type of the helper statement to ground conditional literals.
enum class StmCondLitType : uint8_t {
    empty = 0,      //!< Gather conditional literals for grounding.
    premise = 1,    //!< Gather premises of conditional literals.
    conclusion = 2, //!< Gather conclusions of conditional literals.
};
//! Print the type.
auto operator<<(std::ostream &out, StmCondLitType type) -> std::ostream &;

//! Helper statement to ground conditional literals.
class StmCondLit : public Stm {
  public:
    //! Construct the statement.
    StmCondLit(StmCondLitType type, StateCondLit &base, ULitVec body, size_t prio, size_t index,
               ProfileNodeInternal *node)
        : state_{&base}, body_{std::move(body)}, prio_{prio}, index_{index}, node_{node}, type_{type} {}

  private:
    // statement interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // solution callback interface
    void do_print_head(std::ostream &out) const override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override;
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    StateCondLit *state_;
    ULitVec body_;
    size_t prio_;
    size_t index_;
    ProfileNodeInternal *node_;
    StmCondLitType type_;
};

//! @}

} // namespace CppClingo::Ground
