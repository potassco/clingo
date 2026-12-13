#pragma once

#include <clingo/ground/literal.hh>
#include <clingo/ground/matcher.hh>
#include <clingo/ground/term.hh>

#include <clingo/core/core.hh>
#include <clingo/core/number.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/hash.hh>
#include <clingo/util/small_vector.hh>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <memory>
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
//! literals. A TupleKey identifies a tuple of an atom, so that the tuples
//! of all atoms can be stored in one map; theory atoms use it, too. Each tuple collects the ids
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

    //! Mark the symbols of the bound.
    void mark(SymbolCollector &gc) const {
        if (auto const *bound = std::get_if<1>(&bound_); bound != nullptr) {
            gc.mark(bound->first);
            gc.mark(bound->second);
        }
    }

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

//! Key for the elements of aggregate-like atoms storing their tuple and the
//! index of their atom.
//!
//! The atom index is used to store the elements of all atoms in one map. A
//! key can be marked as a fact after it has been inserted; the mark is
//! ignored by hashing and comparison.
template <class T> class TupleKey {
  private:
    struct priv_tag {};

  public:
    //! Construct the key with an uninitialized tuple.
    TupleKey([[maybe_unused]] priv_tag tag, size_t atom_idx, size_t n) : n_{n << 1}, atom_idx_{atom_idx} {}
    //! Prevent copying and moving.
    TupleKey(TupleKey const &other) = delete;

    //! Construct a key for a tuple of the given size.
    //!
    //! The key is constructed in the given target, which is allocated if it
    //! is null; a reused target must have room for n values. The tuple is
    //! filled by calling fill with a span of n values, and the result of
    //! fill is returned.
    template <class F>
    static auto construct(std::pmr::monotonic_buffer_resource &mbr, size_t atom_idx, size_t n, TupleKey *&target,
                          F &&fill) -> bool {
        if (target == nullptr) {
            target = static_cast<TupleKey *>(mbr.allocate(sizeof(TupleKey) + (n * sizeof(T)), alignof(TupleKey)));
        } else {
            std::destroy_at(target);
        }
        std::construct_at(target, priv_tag{}, atom_idx, n);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay)
        return std::forward<F>(fill)(std::span<T>{target->vals_, n});
    }

    //! Mark the tuple as a fact.
    void mark_fact() const { n_ |= 1; }
    //! Check whether the tuple is marked as a fact.
    [[nodiscard]] auto fact() const -> bool { return (n_ & 1) != 0; }
    //! Get the size of the tuple.
    [[nodiscard]] auto size() const -> size_t { return n_ >> 1; }
    //! Get the tuple.
    [[nodiscard]] auto span() const -> std::span<T const> {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay)
        return {vals_, size()};
    }
    //! Compute a hash for the key.
    [[nodiscard]] auto hash() const -> size_t { return Util::value_hash_combine(atom_idx_, size(), span()); }
    //! Compare two keys.
    friend auto operator==(TupleKey const &a, TupleKey const &b) -> bool {
        return a.atom_idx_ == b.atom_idx_ && std::ranges::equal(a.span(), b.span());
    }

  private:
    mutable size_t n_;
    size_t atom_idx_;
    // NOLINTBEGIN
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    T vals_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
    // NOLINTEND
};

//! Key for the elements of body and head aggregates.
using ElementKeyAggr = TupleKey<Symbol>;

//! Construct an element key evaluating the given tuple.
//!
//! The key is constructed in the given target, which is allocated if it is
//! null. Returns false if the tuple cannot be evaluated or, unless
//! keep_neutral is set, its weight is neutral for the aggregate function.
[[nodiscard]] auto construct_elem_key(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx,
                                      AggregateFunction fun, size_t atom_idx, UTermVec const &tuple, bool &logged,
                                      bool keep_neutral, ElementKeyAggr *&target) -> bool;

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

//! Literal binding the global variables of an element to those of an atom.
//!
//! It is the last literal of the body of an element statement and provides
//! the index of the matched atom. The state must provide the recursive index
//! of its atoms and whether the bodies of its elements are single pass.
template <class State> class LitMatchAggr : public Lit, private MatchAggr<State> {
  public:
    //! Construct the literal.
    explicit LitMatchAggr(State &state) : MatchAggr<State>{state} {}

    //! Get the index of the last matched atom.
    [[nodiscard]] auto offset() const -> size_t { return offset_; }

  private:
    using MatchAggr<State>::state;

    void do_vars(VariableSet &vars, VarSelectMode mode) const override {
        if (mode != VarSelectMode::depend) {
            vars.insert(state().global().begin(), state().global().end());
        }
    }

    [[nodiscard]] auto do_domain() const -> bool override {
        // this is an auxiliary literal for binding variables
        return true;
    }

    [[nodiscard]] auto do_single_pass() const -> bool override { return state().single_pass_body(); }

    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override {
        offset_ = invalid_offset;
        auto &match = static_cast<MatchAggr<State> &>(*this);
        auto index = std::optional<size_t>{};
        if (state().index() != stratified_index && type == MatcherType::new_atoms) {
            index = state().index();
        }
        return {make_atom_matcher(mbr, bound, state().base(), match, type, offset_), index};
    }

    [[nodiscard]] auto do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override {
        // NOTE: the literal binds the global variables and the atoms are the
        // domain of the element, so it is matched first
        return 0;
    }

    [[nodiscard]] auto do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> override {
        return std::nullopt;
    }

    void do_print(std::ostream &out) const override { state().print(out, true); }

    auto do_output([[maybe_unused]] EvalContext const &ctx, [[maybe_unused]] OutputLit &out) const -> bool override {
        return false;
    }

    [[nodiscard]] auto do_copy() const -> ULit override {
        // NOTE: element statements reference their literal to get the matched
        // atom, so copies must not end up in their bodies
        return std::make_unique<LitMatchAggr>(state());
    }

    [[nodiscard]] auto do_hash() const -> size_t override {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        return Util::value_hash(reinterpret_cast<uintptr_t>(&state()));
    }

    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override {
        auto const *x = dynamic_cast<LitMatchAggr const *>(&other);
        return x != nullptr && &state() == &x->state();
    }

    size_t offset_ = invalid_offset;
};

//! @}

} // namespace CppClingo::Ground
