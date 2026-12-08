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

#include <memory_resource>
#include <span>

namespace CppClingo::Ground {

//! @addtogroup ground_bdcondlit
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

//! A map from an atom + local variables to an element of a conditional literal.
//!
//! NOTE: Util::array_equal_to compares keys with Symbol's operator==, which
//! only compares representations and never dereferences them. Unlike
//! hashing, this is also valid for the atom index at the front of a key.
using MapElemCondLit = Util::ordered_map<Symbol const *, StateCondLitElem, CondLitElemHash, Util::array_equal_to>;

//! Capture (the state of) a conditional literal.
//!
//! This is referred to as atom in the code.
class StateAtomCondLit {
  public:
    StateAtomCondLit() = default;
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
using MapAtomCondLit = Util::ordered_map<Symbol const *, StateAtomCondLit, Util::array_hash, Util::array_equal_to>;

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
          elems_{0, CondLitElemHash{local_.size() + 1}, Util::array_equal_to{local_.size() + 1}}, base_empty_{atoms_},
          base_premise_{elems_}, base_lit_{atoms_}, index_{index}, has_conclusion_{has_conclusion},
          sp_premise_{sp_premise}, domain_{domain} {
        temp_syms_.reserve(std::max(global_.size(), local_.size() + 1));
    }

    //! Get the variables occurring in the conditional literal.
    void vars(VariableSet &res, bool all) const;

    //! Get the variables occurring in the conditional literal.
    [[nodiscard]] auto vars(bool all) const -> VariableSet;

    //! Get the global variables of the literal.
    [[nodiscard]] auto vars_global() const -> VariableVec const &;

    //! Get the local variables of the literal.
    [[nodiscard]] auto vars_local() const -> VariableVec const &;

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
    //! atom does not exist.
    [[nodiscard]] auto elem_find(Assignment const &ass, MapAtomCondLit::iterator it) -> MapElemCondLit::iterator;

    //! Output the now complete conditional literal.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;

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
        eval_.reserve(type_ == LitCondLitType::premise
                          ? std::max(state_->vars_global().size(), state_->vars_local().size() + 1)
                          : state_->vars_global().size());
    }

    //! Get the variables of the matcher.
    [[nodiscard]] auto vars() const -> VariableSet;

    //! Get the signature of the matcher.
    [[nodiscard]] auto signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind) const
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
    size_t offset_ = 0;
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
class StateAtomCondLitStrat {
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
          atoms_{0, Util::array_hash{global_.size()}, Util::array_equal_to{global_.size()}}, domain_{domain} {
        temp_syms_.reserve(global_.size());
    }

    //! Get the variables occurring in the conditional literal.
    void vars(VariableSet &res, bool all) const;
    //! Get the variables occurring in the conditional literal.
    [[nodiscard]] auto vars(bool all) const -> VariableSet;
    //! Get the global variables of the literal.
    [[nodiscard]] auto vars_global() const -> VariableVec const &;
    //! Get the local variables of the literal.
    [[nodiscard]] auto vars_local() const -> VariableVec const &;
    //! Return true if all contained literals are domain.
    [[nodiscard]] auto domain() const -> bool;

    //! Add the literal for the global variables in the assignment and make
    //! it the current one.
    //!
    //! Returns true if the literal has not been added before.
    [[nodiscard]] auto add(Assignment const &ass) -> bool;
    //! Get the current literal.
    [[nodiscard]] auto current() -> StateAtomCondLitStrat &;
    //! Find the literal for the global variables in the assignment.
    //!
    //! The literal must have been added before.
    [[nodiscard]] auto find(Assignment const &ass) -> StateAtomCondLitStrat &;
    //! Add an element with the given premise to the current literal.
    //!
    //! Returns false if the literal is false afterward.
    [[nodiscard]] auto add_premise(EvalContext const &ctx, std::span<ULit const> premise) -> bool;
    //! Output the literal for the global variables in the assignment.
    //!
    //! The literal is defined when it is output for the first time. Returns
    //! false if the literal is a fact.
    [[nodiscard]] auto output_lit(EvalContext const &ctx, OutputLit &out) -> bool;

    //! Nothing to output because literals are defined when they are output.
    void output(Logger &log, SymbolStore &store, OutputStm &out) override;

  private:
    using AtomMap = Util::ordered_map<Symbol const *, StateAtomCondLitStrat, Util::array_hash, Util::array_equal_to>;

    // NOTE: the keys of the literals live as long as the state
    std::pmr::monotonic_buffer_resource mbr_;
    VariableVec local_;
    VariableVec global_;
    std::vector<Symbol> temp_syms_;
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
