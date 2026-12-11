#pragma once

#include <clingo/ground/literal.hh>
#include <clingo/ground/matcher.hh>
#include <clingo/ground/term.hh>

#include <clingo/core/core.hh>
#include <clingo/core/number.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/small_vector.hh>

#include <cassert>
#include <cstdint>
#include <iterator>
#include <memory_resource>
#include <optional>
#include <ostream>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace CppClingo::Ground {

//! @addtogroup ground_aggr
//!
//! Parts shared by the aggregate grounders. The atoms of body and head
//! aggregates are identified by an AtomKeyAggr holding the values of their
//! global variables and guards, and MatchAggr matches them in helper
//! literals. An ElementKeyAggr identifies a tuple of an atom, so that the
//! tuples of all atoms can be stored in one map. Each tuple collects the ids
//! of its conditions (add_cond and update_conds), and BoundAggr bounds the
//! value an atom can take given its tuples.
//! @{

//! The lower and upper bound for the value of a body or head aggregate.
//!
//! Only valid weights are accumulated: numbers for sum aggregates,
//! non-negative ones for sum+ aggregates.
class BoundAggr {
  public:
    //! Initialize for the given aggregate function.
    explicit BoundAggr(AggregateFunction fun) : bound_{init_(fun)} {}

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

//! The elements of an atom of a multi-pass body or head aggregate.
//!
//! The elements are given by their indices in the element map of the
//! aggregate and are propagated in the order they are added. The atom also
//! stores its unique id once it has been output.
class AtomAggrElems {
  public:
    //! Add a new element.
    void add_elem(size_t idx);
    //! Get the aggregate elements.
    [[nodiscard]] auto elems() const -> std::span<size_t const>;
    //! Get the aggregate elements to propagate.
    [[nodiscard]] auto todo() const -> std::span<size_t const>;

    //! Get the unique id of the aggregate.
    [[nodiscard]] auto uid() const -> std::optional<size_t>;
    //! Set the unique id of the aggregate.
    void uid(size_t uid);

  protected:
    //! Enqueue the atom if it is not yet enqueued and has pending changes.
    auto enqueue_(bool pending) -> bool;
    //! Dequeue the atom and mark all elements as propagated.
    void dequeue_();

    //! Get a flag that derived classes can use.
    //!
    //! It is stored in a spare bit to keep atoms compact.
    [[nodiscard]] auto extra_() const -> bool { return extra_bit_ != 0; }
    //! Set the flag that derived classes can use.
    void set_extra_() { extra_bit_ = 1; }

  private:
    std::vector<size_t> elems_;
    size_t uid_ = invalid_offset;
    uint64_t propagated_ : 62 = 0;
    uint64_t enqueued_ : 1 = 0;
    uint64_t extra_bit_ : 1 = 0;
};

//! Add a condition id to the sorted and unique ids of a tuple.
//!
//! Condition ids are mostly created in increasing order, so they are
//! appended in the common case.
void add_cond(Util::small_vector<size_t> &conds, size_t cond);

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
//!
//! The head of a head aggregate element is printed between the global
//! variables and the tuple if given, where a null pointer stands for #true.
void print_elem_head(std::ostream &out, VariableVec const &global, UTermVec const &tuple,
                     std::optional<Term const *> head = std::nullopt);

//! Print a non-ground representation of a body or head aggregate.
void print_aggr(std::ostream &out, AggregateFunction fun, VariableVec const &global, GuardVec const &guards,
                size_t index);

//! Helper class to construct symbol arrays identifying body and head
//! aggregate atoms.
//!
//! The array holds the values of the global variables followed by the values
//! of the guards. Its size is not stored here.
class AtomKeyAggr {
  private:
    struct priv_tag {};

  public:
    //! Construct the key from the global variables and guards.
    AtomKeyAggr(priv_tag tag, EvalContext const &ctx, VariableVec const &global, GuardVec const &guards, bool &res);
    //! Construct the key from the given symbols.
    AtomKeyAggr(priv_tag tag, Symbol const *tuple, size_t n);
    //! Prevent copying and moving.
    AtomKeyAggr(AtomKeyAggr const &other) = delete;

    //! Construct a key from the global variables and guards.
    //!
    //! The key is constructed in the given target, which is allocated if it
    //! is null. Returns false if evaluating the guards fails.
    static auto construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx, VariableVec const &global,
                          GuardVec const &guards, AtomKeyAggr *&target) -> bool;
    //! Construct a key from the given symbols.
    //!
    //! This function might create keys for atoms without definitions, which
    //! can happen for negated atoms potentially derived later on.
    static void construct(std::pmr::monotonic_buffer_resource &mbr, Symbol const *tuple, size_t n,
                          AtomKeyAggr *&target);

    //! Get the values of the global variables followed by the guards.
    [[nodiscard]] auto syms() const -> Symbol const *;

  private:
    // NOLINTBEGIN
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    Symbol syms_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
    // NOLINTEND
};

//! Key for aggregate elements storing their tuple and their aggregate index.
//!
//! The atom index is used to store all elements in one big hash table.
class ElementKeyAggr {
  private:
    struct priv_tag {};

  public:
    //! Construct the element.
    ElementKeyAggr(priv_tag tag, EvalContext const &ctx, AggregateFunction fun, size_t atom_idx, UTermVec const &tuple,
                   bool &logged, bool &res);
    //! Prevent copying and moving.
    ElementKeyAggr(ElementKeyAggr const &other) = delete;
    //! Construct an element key evaluating the given tuple.
    //!
    //! The key is constructed in the given target, which is allocated if it
    //! is null. Returns false if the tuple cannot be evaluated or its weight
    //! is irrelevant for the aggregate function.
    [[nodiscard]] static auto construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx,
                                        AggregateFunction fun, size_t atom_idx, UTermVec const &tuple, bool &logged,
                                        ElementKeyAggr *&target) -> bool;

    //! Get the tuple.
    [[nodiscard]] auto span() const -> SymbolSpan;
    //! Compute a hash for the key.
    [[nodiscard]] auto hash() const -> size_t;
    //! Compare to element keys.
    friend auto operator==(ElementKeyAggr const &a, ElementKeyAggr const &b) -> bool;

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

//! Get the guard values of an aggregate atom for output.
//!
//! The values follow the values of the global variables in the atom key.
void guard_values(GuardVec const &guards, Symbol const *vals, std::vector<OutputStm::Guard> &out);

//! Output the atoms of a multi-pass body or head aggregate referenced by
//! rules.
//!
//! The atoms are given by an atom map whose keys hold the values of the
//! global variables followed by the guards, and the elements by an element
//! map. The function out is called with the unique id, the elements, and
//! the guards of each atom.
template <class AtomMap, class ElementMap, class Out>
void output_aggr(AtomMap const &atoms, ElementMap const &tuples, size_t num_global, GuardVec const &guards, Out out) {
    using Conds = std::span<typename ElementMap::mapped_type::value_type const>;
    auto elems = std::vector<std::pair<SymbolSpan, Conds>>{};
    auto vals = std::vector<OutputStm::Guard>{};
    for (auto const &[key, atom] : atoms) {
        if (auto uid = atom.uid(); uid) {
            elems.clear();
            for (auto const &elem_idx : atom.elems()) {
                auto const &[tuple, conds] = *tuples.nth(elem_idx);
                elems.emplace_back(tuple->span(), conds);
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            guard_values(guards, key + num_global, vals);
            out(*uid, elems, vals);
        }
    }
}

//! A term like object used to match body and head aggregate atoms.
//!
//! The atoms are identified by the values of the global variables followed
//! by the values of the guards. States without guards, like disjunctions,
//! identify their atoms by the values of the global variables only.
template <class State> class MatchAggr {
  public:
    //! The key to match against.
    using Key = Symbol const *;

    //! Construct the matcher.
    explicit MatchAggr(State &state) : state_{&state} {
        auto n = state_->global().size();
        if constexpr (has_guards) {
            n += state_->guards().size();
        }
        eval_.reserve(n);
    }

    //! Get the variables of the matcher.
    [[nodiscard]] auto vars() const -> VariableSet {
        return VariableSet{state_->global().begin(), state_->global().end()};
    }

    //! Get the signature of the matcher.
    [[nodiscard]] static auto signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind)
        -> VariableVec {
        return {bound.begin(), bound.end()};
    }

    //! Match the given atom by binding the global variables.
    [[nodiscard]] auto match(EvalContext const &ctx, Symbol const *sym) const -> bool {
        for (auto var : state_->global()) {
            // NOTE: the matchers unbind all variables of the literal before matching
            assert(!ctx.ass()[var].has_value());
            ctx.ass()[var] = *sym;
            sym = std::next(sym);
        }
        return true;
    }

    //! Evaluate the atom w.r.t. the given assignment.
    //!
    //! Returns nothing if a guard cannot be evaluated.
    [[nodiscard]] auto eval(EvalContext const &ctx) const -> std::optional<Symbol const *> {
        eval_.clear();
        for (auto var : state_->global()) {
            // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
            eval_.emplace_back(ctx.ass()[var].value());
        }
        if constexpr (has_guards) {
            for (auto const &guard : state_->guards()) {
                if (auto sym = guard.second->eval(ctx); sym) {
                    eval_.emplace_back(*sym);
                } else {
                    return std::nullopt;
                }
            }
        }
        return eval_.data();
    }

    //! Print a string representation of the matcher.
    friend auto operator<<(std::ostream &out, MatchAggr const &m) -> std::ostream & {
        m.state_->print(out, false);
        return out;
    }

    //! Get the associated state.
    [[nodiscard]] auto state() const -> State & { return *state_; }

  private:
    static constexpr bool has_guards = requires(State const &state) { state.guards(); };

    std::vector<Symbol> mutable eval_;
    State *state_;
};

//! @}

} // namespace CppClingo::Ground
