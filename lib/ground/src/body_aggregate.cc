#include <clingo/ground/body_aggregate.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/print.hh>

#include <algorithm>
#include <limits>

// #define DEBUG_AGGR
#ifdef DEBUG_AGGR
#include <iostream>
#endif

namespace CppClingo::Ground {

// definition of BoundBdAggr

void BoundBdAggr::accumulate(AggregateFunction fun, SymbolSpan tup, bool fact) {
    assert(fun != AggregateFunction::count && !tup.empty());
    if (fun == AggregateFunction::min) {
        auto &val = std::get<1>(bound_);
        val.first = std::min(tup.front(), val.first);
        if (fact) {
            val.second = std::min(tup.front(), val.second);
        }
    } else if (fun == AggregateFunction::max) {
        auto &val = std::get<1>(bound_);
        val.second = std::max(tup.front(), val.second);
        if (fact) {
            val.first = std::max(tup.front(), val.first);
        }
    } else if (tup.front().type() == SymbolType::number) {
        auto const &num = tup.front().num();
        if (fun == AggregateFunction::sum || num > 0) {
            auto &val = std::get<0>(bound_);
            if (fact) {
                val.first += num;
                val.second += num;
            } else if (num < 0) {
                val.first += num;
            } else {
                val.second += num;
            }
        }
    }
}

auto BoundBdAggr::propagate(GuardVec const &guards, Symbol const *vals) const -> std::pair<bool, bool> {
    const auto *it = vals;
    bool fact = true;
    for (auto const &guard : guards) {
        auto rel = guard.first;
        auto res = std::visit(
            [it, rel]<class T>(T const &x) -> std::pair<bool, bool> {
                switch (rel) {
                    case Relation::less: {
                        return {x.first < *it, x.second < *it};
                    }
                    case Relation::less_equal: {
                        return {x.first <= *it, x.second <= *it};
                    }
                    case Relation::greater: {
                        return {x.second > *it, x.first > *it};
                    }
                    case Relation::greater_equal: {
                        return {x.second >= *it, x.first >= *it};
                    }
                    case Relation::equal: {
                        return {x.first <= *it && *it <= x.second, *it == x.first && *it == x.second};
                    }
                    case Relation::not_equal: {
                        return {*it != x.first || *it != x.second, x.first > *it || *it > x.second};
                    }
                }
                Util::unreachable();
            },
            bound_);
        if (!res.first) {
            return {false, false};
        }
        fact = fact && res.second;
        it = std::next(it);
    }
    return {true, fact};
}

auto BoundBdAggr::decide(AggregateFunction fun, GuardVec const &guards, Symbol const *vals) const
    -> std::optional<bool> {
    assert(fun != AggregateFunction::sum && fun != AggregateFunction::count);
    // the value lies in [L,sup] with L the lower bound of the facts or, for
    // #min, in [inf,U] with U their upper bound
    auto up = fun != AggregateFunction::min;
    const auto *it = vals;
    auto fact = true;
    for (auto const &guard : guards) {
        auto rel = guard.first;
        // check whether the guard can still hold (first) and whether it
        // holds no matter which tuples follow (second)
        auto res = std::visit(
            [it, rel, up]<class T>(T const &x) -> std::pair<bool, bool> {
                if (up) {
                    auto const &l = x.first;
                    switch (rel) {
                        case Relation::less: {
                            return {l < *it, false};
                        }
                        case Relation::less_equal:
                        case Relation::equal: {
                            return {l <= *it, false};
                        }
                        case Relation::greater:
                        case Relation::not_equal: {
                            return {true, l > *it};
                        }
                        case Relation::greater_equal: {
                            return {true, l >= *it};
                        }
                    }
                } else {
                    auto const &u = x.second;
                    switch (rel) {
                        case Relation::less:
                        case Relation::not_equal: {
                            return {true, u < *it};
                        }
                        case Relation::less_equal: {
                            return {true, u <= *it};
                        }
                        case Relation::greater: {
                            return {u > *it, false};
                        }
                        case Relation::greater_equal:
                        case Relation::equal: {
                            return {u >= *it, false};
                        }
                    }
                }
                Util::unreachable();
            },
            bound_);
        if (!res.first) {
            return false;
        }
        fact = fact && res.second;
        it = std::next(it);
    }
    return fact ? std::make_optional(true) : std::nullopt;
}

auto BoundBdAggr::init_(AggregateFunction fun) -> Bound {
    if (fun == AggregateFunction::min) {
        return Bound{std::in_place_index<1>, SymbolStore::sup(), SymbolStore::sup()};
    }
    if (fun == AggregateFunction::max) {
        return Bound{std::in_place_index<1>, SymbolStore::inf(), SymbolStore::inf()};
    }
    return Bound{std::in_place_index<0>, 0, 0};
}

// definition of AtomKeyBdAggr and ElementKeyBdAggr

// NOLINTBEGIN

class AtomKeyBdAggr {
  private:
    struct priv_tag {};

  public:
    //! Construct the atom key.
    AtomKeyBdAggr([[maybe_unused]] priv_tag tag, EvalContext const &ctx, VariableVec const &global,
                  GuardVec const &guards, bool &res) {
        auto *it = syms_;
        for (auto const &var : global) {
            *it++ = ctx.ass()[var].value();
        }
        for (auto const &guard : guards) {
            if (auto val = guard.second->eval(ctx); val) {
                *it++ = *val;
            } else {
                return;
            }
        }
        res = true;
    }
    //! Construct the atom key.
    AtomKeyBdAggr([[maybe_unused]] priv_tag tag, Symbol const *tuple, size_t n) { std::copy_n(tuple, n, syms_); }

    //! Construct an atom key from the global variables and guards.
    //!
    //! Returns false if evaluating the guards fails.
    static auto construct(auto &mbr, EvalContext const &ctx, VariableVec const &global, GuardVec const &guards,
                          AtomKeyBdAggr *&target) -> bool {
        if (target == nullptr) {
            auto n = (global.size() + guards.size()) * sizeof(Symbol);
            target = static_cast<AtomKeyBdAggr *>(mbr.allocate(n, alignof(AtomKeyBdAggr)));
        } else {
            std::destroy_at(target);
        }
        bool res = false;
        std::construct_at(target, priv_tag{}, ctx, global, guards, res);
        return res;
    }
    //! Construct an atom key from the given symbols.
    //!
    //! This function might create keys for atoms without definitions, which
    //! can happen for negated atoms potentially derived later on.
    static void construct(auto &mbr, Symbol const *tuple, size_t n, AtomKeyBdAggr *&target) {
        if (target == nullptr) {
            target = static_cast<AtomKeyBdAggr *>(mbr.allocate(n * sizeof(Symbol), alignof(AtomKeyBdAggr)));
        } else {
            std::destroy_at(target);
        }
        std::construct_at(target, priv_tag{}, tuple, n);
    }

    //! Return the symbols representing the atom key.
    auto syms() -> Symbol const * { return syms_; }

  private:
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    Symbol syms_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
};

ElementKeyBdAggr::ElementKeyBdAggr([[maybe_unused]] priv_tag tag, EvalContext const &ctx, AggregateFunction fun,
                                   size_t atom_idx, UTermVec const &tuple, bool &logged, bool &res)
    : n_{tuple.size()}, atom_idx_{atom_idx} {
    // NOTE: the rewrite drops elements with empty tuples and count
    // aggregates have a weight
    assert(fun != AggregateFunction::count && !tuple.empty());
    auto *it = syms_;
    auto jt = tuple.begin();
    // check the weight of the tuple
    auto val = (*jt)->eval(ctx);
    if (!val) {
        return;
    }
    if (!relevant_val(fun, *val)) {
        neutral_val(fun) !=
            *val &&expect(ctx, (*jt)->loc(), logged, expected_weight(fun), " expected (got ", *val, ")");
        return;
    }
    *it = *val;
    // evaluate the remaining terms
    for (++jt, ++it; jt != tuple.end(); ++jt, ++it) {
        if (auto val = (*jt)->eval(ctx); val) {
            *it = *val;
        } else {
            return;
        }
    }
    res = true;
}

auto ElementKeyBdAggr::construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx,
                                 AggregateFunction fun, size_t atom_idx, UTermVec const &tuple, bool &logged,
                                 ElementKeyBdAggr *&target) -> bool {
    auto n = sizeof(ElementKeyBdAggr) + tuple.size() * sizeof(Symbol);
    if (target == nullptr) {
        target = static_cast<ElementKeyBdAggr *>(mbr.allocate(n, alignof(ElementKeyBdAggr)));
    } else {
        std::destroy_at(target);
    }
    bool res = false;
    std::construct_at(target, priv_tag{}, ctx, fun, atom_idx, tuple, logged, res);
    return res;
}

auto ElementKeyBdAggr::span() const -> SymbolSpan {
    return SymbolSpan{syms_, n_};
}

auto ElementKeyBdAggr::hash() const -> size_t {
    return Util::value_hash_combine(n_, atom_idx_, span());
}

auto operator==(ElementKeyBdAggr const &a, ElementKeyBdAggr const &b) -> bool {
    return a.atom_idx_ == b.atom_idx_ && a.n_ == b.n_ && std::equal(a.span().begin(), a.span().end(), b.span().begin());
}

// NOLINTEND

namespace {

//! Print a non-ground representation of a body aggregate.
void print_aggr(std::ostream &out, AggregateFunction fun, VariableVec const &global, GuardVec const &guards,
                size_t index) {
    auto it = guards.begin();
    if (guards.size() > 1) {
        out << *it->second << " " << flip(it->first) << " ";
        ++it;
    }
    out << fun << "(" << Util::p_range(global, [](std::ostream &out, auto var) { out << "X_" << var; }) << ")";
    if (index != stratified_index) {
        out << "[" << index << "]";
    }
    for (auto ie = guards.end(); it != ie; ++it) {
        out << " " << it->first << " " << *it->second;
    }
}

//! Add a condition id to the sorted and unique ids of a tuple.
//!
//! Condition ids are mostly created in increasing order, so they are
//! appended in the common case.
void add_cond(Util::small_vector<size_t> &conds, size_t cond) {
    if (conds.empty() || conds.back() < cond) {
        conds.emplace_back(cond);
    } else if (auto *it = std::ranges::lower_bound(conds, cond); *it != cond) {
        conds.emplace(it, cond);
    }
}

//! Print the head of an aggregate element.
void print_elem_head(std::ostream &out, VariableVec const &global, UTermVec const &tuple) {
    auto p_var = [](std::ostream &out, auto const &x) { out << "X_" << x; };
    auto p_term = [](std::ostream &out, auto const &x) { out << *x; };
    out << "#elem(g(" << Util::p_range(global, p_var) << "),t(" << Util::p_range(tuple, p_term) << "))";
}

} // namespace

// definition of AtomBdAggr

auto AtomBdAggr::bound() -> BoundBdAggr & {
    return bound_;
}

[[nodiscard]] auto AtomBdAggr::derived_idx() const -> size_t {
    assert(state_ != AtomBdAggrState::unknown);
    return derived_idx_;
}

void AtomBdAggr::derived_idx(size_t idx) {
    assert(state_ != AtomBdAggrState::unknown);
    derived_idx_ = idx;
}

[[nodiscard]] auto AtomBdAggr::state() const -> AtomBdAggrState {
    return state_;
}

void AtomBdAggr::state(AtomBdAggrState state) {
    assert(state_ == AtomBdAggrState::unknown);
    state_ = state;
}

auto AtomBdAggr::enqueue() -> bool {
    if (!enqueued_ && state_ == AtomBdAggrState::unknown && (propagated_ < elems_.size() || elems_.empty())) {
        enqueued_ = true;
        return true;
    }
    return false;
}

void AtomBdAggr::dequeue() {
    assert(enqueued_);
    propagated_ = elems_.size();
    enqueued_ = false;
}

void AtomBdAggr::add_elem(size_t idx) {
    elems_.emplace_back(idx);
}

auto AtomBdAggr::elems() const -> std::span<size_t const> {
    return std::span{elems_.begin(), elems_.end()};
}

auto AtomBdAggr::todo() -> std::span<size_t const> {
    return std::span{elems_.begin() + static_cast<std::ptrdiff_t>(propagated_), elems_.end()};
}

auto AtomBdAggr::uid() const -> std::optional<size_t> {
    return uid_ != invalid_offset ? std::make_optional(uid_) : std::nullopt;
}

void AtomBdAggr::uid(size_t uid) {
    assert(uid_ == invalid_offset || uid_ == uid);
    uid_ = uid;
}

// definition of BaseAggr

auto BaseBdAggr::is_fact(Symbol const *sym) const -> bool {
    auto it = atoms_.find(sym);
    return it != atoms_.end() && it->second.state() == AtomBdAggrState::fact;
}

void BaseBdAggr::add(AtomMap::iterator it) {
    // This function is called during propagate where the state is set to
    // something other than unknown.
    assert(it->second.state() != AtomBdAggrState::unknown);
    it.value().derived_idx(derived_.size());
    derived_.add(static_cast<size_t>(std::distance(atoms_.begin(), it)));
}

auto BaseBdAggr::size() const -> size_t {
    return derived_.size();
}

auto BaseBdAggr::index(Symbol const *sym) const -> size_t {
    if (auto it = atoms_.find(sym); it != atoms_.end() && it->second.state() != AtomBdAggrState::unknown) {
        return it->second.derived_idx();
    }
    return size();
}

auto BaseBdAggr::nth(size_t i) const -> AtomMap::const_iterator {
    return atoms_.nth(derived_[i]);
}

auto BaseBdAggr::nth(size_t i) -> AtomMap::iterator {
    return atoms_.nth(derived_[i]);
}

auto BaseBdAggr::atoms() -> AtomMap & {
    return atoms_;
}

// definition of StateBdAggr

auto StateBdAggr::global() const -> VariableVec const & {
    return global_;
}

auto StateBdAggr::guards() const -> GuardVec const & {
    return guards_;
}

auto StateBdAggr::domain() const -> bool {
    return domain_;
}

auto StateBdAggr::monotone() const -> bool {
    return monotone_;
}

auto StateBdAggr::index() const -> size_t {
    return index_;
}

auto StateBdAggr::propagate() -> bool {
    bool res = false;
    for (auto atom_idx : queue_) {
        auto it = base_.atoms().nth(atom_idx);
        auto &state = it.value();
        for (auto elem_idx : state.todo()) {
            auto elem = tuples_.nth(elem_idx);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay)
            state.bound().accumulate(fun_, elem.key()->span(), elem->second.empty());
#ifdef DEBUG_AGGR
            std::cerr << "accumulate: a: " << atom_idx << " e: " << elem_idx << " t:";
            for (auto val : elem.key()->span()) {
                std::cerr << " " << val;
            }
            if (elem->second.empty()) {
                std::cerr << " [f]";
            }
            std::cerr << "\n";
#endif
        }

        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (auto [match, fact] = state.bound().propagate(guards_, it.key() + global_.size()); match) {
            // NOTE: elements of later passes can only invalidate facts of
            // non-monotone aggregates
            if (fact && monotone()) {
                state.state(AtomBdAggrState::fact);
#ifdef DEBUG_AGGR
                std::cerr << "propagate: a: " << atom_idx << " [f]\n";
#endif
            } else {
                state.state(AtomBdAggrState::derived);
#ifdef DEBUG_AGGR
                std::cerr << "propagate: a: " << atom_idx << "\n";
#endif
            }
            res = true;
            base_.add(it);
        }
        state.dequeue();
    }
    queue_.clear();
    return res;
}

void StateBdAggr::enqueue_(AtomMap::iterator it) {
    if (auto &state = it.value(); state.enqueue()) {
        queue_.emplace_back(atom_index_(it));
    }
}

auto StateBdAggr::insert_atom(EvalContext const &ctx) -> std::optional<std::pair<AtomMap::iterator, bool>> {
    if (AtomKeyBdAggr::construct(*mbr_, ctx, global_, guards_, atom_key_)) {
        auto [it, ins] = base_.atoms().try_emplace(atom_key_->syms(), fun_);
        if (ins) {
            atom_key_ = nullptr;
            enqueue_(it);
        }
        return std::make_optional<std::pair<AtomMap::iterator, bool>>(it, ins);
    }
    return std::nullopt;
}

auto StateBdAggr::insert_atom(Symbol const *tuple) -> AtomMap::iterator {
    AtomKeyBdAggr::construct(*mbr_, tuple, global_.size() + guards_.size(), atom_key_);
    auto [it, ins] = base_.atoms().try_emplace(atom_key_->syms(), fun_);
    if (ins) {
        atom_key_ = nullptr;
    }
    return it;
}

void StateBdAggr::insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmBdAggrElem &elem) {
    if (ElementKeyBdAggr::construct(*mbr_, ctx, fun_, atom_index_(it), elem.tuple_, elem.logged_, elem.elem_key_)) {
        auto [jt, jns] = tuples_.try_emplace(elem.elem_key_);
        if (jns) {
            elem.elem_key_ = nullptr;
            it.value().add_elem(jt - tuples_.begin());
            enqueue_(it);
        }

        // NOTE: an empty vector indicates that one of the conditions is a fact
        auto &conds = jt.value();
        if (!jns && conds.empty()) {
            return;
        }
        if (auto [cond_id, fact] = elem.get_cond_(ctx); fact) {
            conds.clear();
        } else {
            add_cond(conds, cond_id);
        }
    }
}

auto StateBdAggr::atom_index_(AtomMap::iterator it) -> size_t {
    return it - base_.atoms().begin();
}

void StateBdAggr::print(std::ostream &out, bool print_index) {
    print_aggr(out, fun_, global_, guards_, print_index ? index_ : stratified_index);
}

auto StateBdAggr::base() -> BaseBdAggr & {
    return base_;
}

void StateBdAggr::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    std::vector<std::pair<SymbolSpan, std::span<size_t const>>> elems;
    std::vector<std::pair<Relation, Symbol>> guards;
    for (auto const &[tuple, atom] : base_.atoms()) {
        if (auto uid = atom.uid(); uid) {
            elems.clear();
            guards.clear();
            for (auto const &elem_idx : atom.elems()) {
                auto const &[tuple, conds] = *tuples_.nth(elem_idx);
                elems.emplace_back(tuple->span(), conds);
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            auto const *it = tuple + global_.size();
            for (auto &guard : guards_) {
                guards.emplace_back(guard.first, *it);
                it = std::next(it);
            }
            out.bd_aggr(*uid, fun_, elems, guards);
        }
    }
}

// definition of MatchAggr

auto MatchBdAggr::vars() const -> VariableSet {
    return VariableSet{state_->global().begin(), state_->global().end()};
}

auto MatchBdAggr::signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind) const -> VariableVec {
    static_cast<void>(this);
    return {bound.begin(), bound.end()};
}

auto MatchBdAggr::match(EvalContext const &ctx, Symbol const *sym) const -> bool {
    for (auto var : state_->global()) {
        if (auto &opt = ctx.ass()[var]; opt) {
            if (*opt != *sym) {
                return false;
            }
        } else {
            ctx.ass()[var] = *sym;
        }
        sym = std::next(sym);
    }
    return true;
}

auto MatchBdAggr::eval(EvalContext const &ctx) const -> std::optional<Symbol const *> {
    eval_.clear();
    for (auto var : state_->global()) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        eval_.emplace_back(ctx.ass()[var].value());
    }
    for (auto const &guard : state().guards()) {
        if (auto sym = guard.second->eval(ctx); sym) {
            eval_.emplace_back(*sym);
        } else {
            return std::nullopt;
        }
    }
    return eval_.data();
}

auto MatchBdAggr::state() const -> StateBdAggr & {
    return *state_;
}

auto operator<<(std::ostream &out, MatchBdAggr const &m) -> std::ostream & {
    m.state_->print(out, false);
    return out;
}

// definition of LitBdAggr

void LitBdAggr::do_vars(VariableSet &vars, VarSelectMode mode) const {
    switch (mode) {
        case VarSelectMode::all: {
            break;
        }
        case VarSelectMode::provide: {
            if (sign_ == Sign::none) {
                break;
            }
            return;
        }
        case VarSelectMode::depend: {
            if (sign_ != Sign::none) {
                break;
            }
            return;
        }
    }
    vars.insert(state().global().begin(), state().global().end());
}

auto LitBdAggr::do_domain() const -> bool {
    return state().domain() && sign_ == Sign::none && state().monotone();
}

auto LitBdAggr::do_single_pass() const -> bool {
    // NOTE: negated literals are matched once without an update index
    return sign_ != Sign::none;
}

auto LitBdAggr::do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type, std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    symbol_ = nullptr;
    offset_ = invalid_offset;
    auto &match = static_cast<MatchBdAggr &>(*this);
    if (sign_ == Sign::once) {
        return {make_non_fact_matcher(state().base(), match, symbol_), std::nullopt};
    }
    if (sign_ == Sign::twice) {
        return {make_once_matcher(match, symbol_), std::nullopt};
    }
    auto index = std::optional<size_t>{};
    if (type == MatcherType::new_atoms) {
        index = state().index();
    }
    return {make_atom_matcher(mbr, bound, state().base(), match, type, offset_), index};
}

auto LitBdAggr::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // Note: at the time of score computation the aggregate is still empty.
    // Since we decided to split earlier, matching them should always be
    // better than using their body prefix.
    return 0;
}

auto LitBdAggr::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitBdAggr::do_print(std::ostream &out) const {
    out << sign_;
    state().print(out, true);
}

auto LitBdAggr::do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool {
    if (domain()) {
        return false;
    }
    auto it = StateBdAggr::AtomMap::iterator{};
    if (sign_ != Sign::once) {
        if (offset_ != invalid_offset) {
            // the atom was used for matching
            it = state().base().nth(offset_);
            if (it.value().state() == AtomBdAggrState::fact) {
                return false;
            }
        } else {
            // the atom could not be used for matching
            assert(symbol_ != nullptr && sign_ == Sign::twice);
            // ensure presence of atom for output
            it = state().insert_atom(symbol_);
        }
    } else {
        assert(symbol_ != nullptr);
        // ensure presence of atom for output
        it = state().insert_atom(symbol_);
    }
    auto &state = it.value();
    state.uid(out.delayed(sign_, state.uid()));
    return true;
}

auto LitBdAggr::do_copy() const -> ULit {
    return std::make_unique<LitBdAggr>(state(), sign_);
}

auto LitBdAggr::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(&state()));
}

auto LitBdAggr::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitBdAggr const *>(&other);
    return x != nullptr && &state() == &x->state();
}

// definition of StmAggrElem

auto StmBdAggrElem::do_body() const -> ULitVec const & {
    return body_;
}

auto StmBdAggrElem::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    return res;
}

auto StmBdAggrElem::do_is_important(size_t index) const -> bool {
    // Only the literals gathered by do_important and the ones in the
    // condition are important. The remaining ones in the body can be
    // backtracked.
    return index < num_cond_;
}

void StmBdAggrElem::do_init(size_t gen) {
    state_->base().ensure(gen);
}

auto StmBdAggrElem::get_cond_(EvalContext const &ctx) -> std::pair<size_t, bool> {
    auto fact = output_lits(ctx, std::span{body_}.first(num_cond_), ctx.out().cond());
    return {ctx.out().cond_id(), fact};
}

auto StmBdAggrElem::do_report(EvalContext const &ctx) -> bool {
    if (auto it = state_->insert_atom(ctx)) {
        state_->insert_elem(ctx, it->first, *this);
    }
    return true;
}

void StmBdAggrElem::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    // This is called after all statements on the current priority have
    // been processed. Thus, all element aggregation rules have been
    // processed. Here, aggregates that can match are added to the base and
    // are enqueued.
    if (state_->propagate()) {
        queue.propagate(state_->index());
    }
}

auto StmBdAggrElem::do_priority() const -> size_t {
    return priority_;
}

void StmBdAggrElem::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_);
}

void StmBdAggrElem::do_print(std::ostream &out) const {
    out << priority_ << ": ";
    print_head(out);
    out << "[" << state_->index() << "]";
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of StateBdAggrStrat

auto StateBdAggrStrat::global() const -> VariableVec const & {
    return global_;
}

auto StateBdAggrStrat::domain() const -> bool {
    return domain_;
}

auto StateBdAggrStrat::add(EvalContext const &ctx) -> std::optional<bool> {
    if (!AtomKeyBdAggr::construct(*mbr_, ctx, global_, guards_, atom_key_)) {
        return std::nullopt;
    }
    auto [it, ins] = atoms_.try_emplace(atom_key_->syms());
    if (ins) {
        atom_key_ = nullptr;
    }
    current_ = it - atoms_.begin();
    // NOTE: the guards might already decide the empty aggregate
    if (ins && fun_ != AggregateFunction::sum) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        decided_ = facts_.decide(fun_, guards_, it.key() + global_.size());
    }
    return ins;
}

auto StateBdAggrStrat::current() const -> size_t {
    return current_;
}

auto StateBdAggrStrat::atom(size_t index) const -> AtomBdAggrStrat const & {
    return atoms_.nth(index)->second;
}

auto StateBdAggrStrat::add_elem(EvalContext const &ctx, ElemBdAggrStrat &elem) -> bool {
    assert(!decided_);
    // NOTE: a key that was not inserted is reused if it is large enough
    if (elem_key_ != nullptr && elem_key_size_ < elem.tuple_.size()) {
        elem_key_ = nullptr;
    }
    if (elem_key_ == nullptr) {
        elem_key_size_ = elem.tuple_.size();
    }
    if (!ElementKeyBdAggr::construct(elem_mbr_, ctx, fun_, 0, elem.tuple_, elem.logged_, elem_key_)) {
        return true;
    }
    auto [it, ins] = elems_.try_emplace(elem_key_);
    if (ins) {
        elem_key_ = nullptr;
    }
    auto &conds = it.value();
    // NOTE: an empty vector indicates that one of the conditions is a fact
    if (!ins && conds.empty()) {
        return true;
    }
    if (!output_lits(ctx, elem.cond_, ctx.out().cond())) {
        add_cond(conds, ctx.out().cond_id());
        return true;
    }
    conds.clear();
    // the tuple became a fact, which might decide the aggregate
    if (fun_ != AggregateFunction::sum) {
        facts_.accumulate(fun_, it.key()->span(), true);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        decided_ = facts_.decide(fun_, guards_, atoms_.nth(current_).key() + global_.size());
    }
    return !decided_;
}

auto StateBdAggrStrat::decided() const -> bool {
    return decided_.has_value();
}

void StateBdAggrStrat::derive() {
    auto it = atoms_.nth(current_);
    if (decided_) {
        // NOTE: the elements of facts are not needed
        if (*decided_) {
            it.value().derive(AtomBdAggrState::fact, {});
        }
    } else {
        auto bound = BoundBdAggr{fun_};
        for (auto const &[key, conds] : elems_) {
            bound.accumulate(fun_, key->span(), conds.empty());
        }
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (auto [match, fact] = bound.propagate(guards_, it.key() + global_.size()); match) {
            // NOTE: all elements are known, so the elements of facts are not
            // needed; the tuples of the others are copied because the keys
            // are released below
            auto elems = std::vector<AtomBdAggrStrat::Elem>{};
            if (!fact) {
                elems.reserve(elems_.size());
                for (auto jt = elems_.begin(), je = elems_.end(); jt != je; ++jt) {
                    auto tuple = jt.key()->span();
                    auto *syms = static_cast<Symbol *>(mbr_->allocate(tuple.size() * sizeof(Symbol), alignof(Symbol)));
                    std::ranges::uninitialized_copy(tuple, std::span{syms, tuple.size()});
                    elems.emplace_back(SymbolSpan{syms, tuple.size()}, std::move(jt.value()));
                }
            }
            it.value().derive(fact ? AtomBdAggrState::fact : AtomBdAggrState::derived, std::move(elems));
        }
    }
    elems_.clear();
    elem_key_ = nullptr;
    elem_mbr_.release();
    facts_ = BoundBdAggr{fun_};
    decided_.reset();
}

auto StateBdAggrStrat::output_lit(EvalContext const &ctx, size_t index, Sign sign, OutputLit &out) -> bool {
    auto it = atoms_.nth(index);
    auto &atom = it.value();
    // NOTE: a positive literal is true if the aggregate is a fact and a
    // negative one if it is not derived
    if (atom.state() == (sign != Sign::once ? AtomBdAggrState::fact : AtomBdAggrState::unknown)) {
        return false;
    }
    if (auto uid = atom.uid(); uid) {
        std::ignore = out.delayed(sign, uid);
        return true;
    }
    auto uid = out.delayed(sign, std::nullopt);
    out_elems_.clear();
    for (auto const &[tuple, conds] : atom.elems()) {
        out_elems_.emplace_back(tuple, conds);
    }
    out_guards_.clear();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    auto const *val = it.key() + global_.size();
    for (auto const &guard : guards_) {
        out_guards_.emplace_back(guard.first, *val);
        val = std::next(val);
    }
    ctx.out().bd_aggr(uid, fun_, out_elems_, out_guards_);
    atom.define(uid);
    return true;
}

void StateBdAggrStrat::print(std::ostream &out) const {
    print_aggr(out, fun_, global_, guards_, stratified_index);
}

void StateBdAggrStrat::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store,
                              [[maybe_unused]] OutputStm &out) {
}

// definition of ElemBdAggrStrat

auto ElemBdAggrStrat::cond() const -> ULitVec const & {
    return cond_;
}

auto ElemBdAggrStrat::important() const -> VariableSet {
    // NOTE: elements are identified by their tuples, so instances differing
    // only in other local variables of domain literals are duplicates; the
    // linearizer adds the variables of the other literals, whose output
    // depends on them, and the global variables are outer ones
    auto res = VariableSet{};
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    return res;
}

auto ElemBdAggrStrat::do_report(EvalContext const &ctx) -> bool {
    // NOTE: instantiation stops once the aggregate is decided
    return state_->add_elem(ctx, *this);
}

auto ElemBdAggrStrat::do_priority() const -> size_t {
    return 0;
}

void ElemBdAggrStrat::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_);
}

// definition of LitBdAggrStrat

namespace {

class MatcherBdAggrStrat : public OnceMatcher {
  public:
    MatcherBdAggrStrat(StateBdAggrStrat &state, std::vector<Instantiator> insts, size_t &offset, bool positive)
        : state_{&state}, insts_{std::move(insts)}, offset_{&offset}, positive_{positive} {}

  private:
    void do_init(InstantiationContext const &ctx, size_t gen) override {
        for (auto &inst : insts_) {
            inst.init(ctx, gen);
        }
    }
    auto do_once(EvalContext const &ctx) -> bool override {
        auto ins = state_->add(ctx);
        if (!ins) {
            return false;
        }
        *offset_ = state_->current();
        if (*ins) {
            CLINGO_REPORT(ctx.log(), trace) << "<<< begin nested instantiation";
            for (auto &inst : insts_) {
                if (state_->decided()) {
                    break;
                }
                inst.bind(ctx.ass(), state_->global());
                std::ignore = inst.instantiate(ctx.log(), ctx.store(), ctx.out(), nullptr);
            }
            CLINGO_REPORT(ctx.log(), trace) << ">>> end nested instantiation";
            state_->derive();
        }
        return state_->atom(*offset_).state() != (positive_ ? AtomBdAggrState::unknown : AtomBdAggrState::fact);
    }
    void do_print(std::ostream &out) const override { state_->print(out); }

    StateBdAggrStrat *state_;
    InstantiatorVec insts_;
    size_t *offset_;
    bool positive_;
};

} // namespace

void LitBdAggrStrat::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::provide) {
        vars.insert(state_->global().begin(), state_->global().end());
    }
}

auto LitBdAggrStrat::do_domain() const -> bool {
    return state_->domain();
}

auto LitBdAggrStrat::do_single_pass() const -> bool {
    return true;
}

auto LitBdAggrStrat::do_matcher(std::pmr::monotonic_buffer_resource &mbr, [[maybe_unused]] MatcherType type,
                                [[maybe_unused]] std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    auto lin = Linearizer{mbr, EstimateFunction::average, EstimateSelector::pred, AssignmentHeuristic{}};
    auto queue = Queue{};
    lin.start(queue);
    for (auto &elem : elems_) {
        lin.prepare(elem, elem.cond(), elem.important(), state_->global());
    }
    return {std::make_unique<MatcherBdAggrStrat>(*state_, queue.release(), offset_, sign_ != Sign::once), std::nullopt};
}

auto LitBdAggrStrat::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // NOTE: the nested instantiation is expensive, so the literal is placed
    // after all literals binding variables
    return std::numeric_limits<double>::max();
}

auto LitBdAggrStrat::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitBdAggrStrat::do_print(std::ostream &out) const {
    out << sign_;
    state_->print(out);
}

auto LitBdAggrStrat::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    assert(offset_ != invalid_offset);
    return state_->output_lit(ctx, offset_, sign_, out);
}

auto LitBdAggrStrat::do_copy() const -> ULit {
    return std::make_unique<LitBdAggrStrat>(*state_, elems_, sign_);
}

auto LitBdAggrStrat::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(state_));
}

auto LitBdAggrStrat::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitBdAggrStrat const *>(&other);
    return x != nullptr && state_ == x->state_;
}

} // namespace CppClingo::Ground
