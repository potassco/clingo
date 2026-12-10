#include <clingo/ground/assignment_aggregate.hh>

#include <clingo/util/print.hh>
#include <clingo/util/type_traits.hh>

// #define DEBUG_AGGR
#ifdef DEBUG_AGGR
#include <iostream>
#endif

namespace CppClingo::Ground {

// definition of AtomAssignAggr

auto AtomAssignAggr::init_(AggregateFunction fun) -> Values {
    return std::visit(
        // NOLINTNEXTLINE
        []<class T>(T &&x) -> Values {
            Util::small_vector<std::remove_cvref_t<T>> ret;
            ret.emplace_back(std::forward<T>(x));
            return ret;
        },
        neutral_num(fun));
}

void AtomAssignAggr::accumulate(AggregateFunction fun, SymbolSpan tup, bool fact) {
    assert(fun != AggregateFunction::count);
    // NOTE: element keys only store tuples with relevant weights (see ElementKey)
    assert(!tup.empty() && relevant_val(fun, tup.front()));
    auto const &val = tup.front();
    switch (fun) {
        case AggregateFunction::min:
        case AggregateFunction::max: {
            auto &vals = std::get<Util::small_vector<Symbol>>(values_);
            auto cmp = [lt = fun == AggregateFunction::min](auto const &a, auto const &b) {
                return lt ? a < b : b < a;
            };
            if (fact) {
                if (auto *it = std::ranges::lower_bound(vals, val, cmp); it != vals.end()) {
                    vals.erase(it, vals.end());
                    propagated_vals_ = std::min(vals.size(), propagated_vals_);
                    vals.emplace_back(val);
                }
            } else {
                if (auto *it = std::ranges::lower_bound(vals, val, cmp); it != vals.end() && *it != val) {
                    propagated_vals_ = std::min(static_cast<size_t>(it - vals.begin()), propagated_vals_);
                    vals.emplace(it, val);
                }
            }
            break;
        }
        default: {
            auto const &num = val.num();
            auto &vals = std::get<Util::small_vector<Number>>(values_);
            if (fact) {
                propagated_vals_ = 0;
                for (auto &val : vals) {
                    val += num;
                }
            } else {
                auto m = std::ssize(vals);
                auto n = std::ssize(vals);
                auto p = static_cast<std::ptrdiff_t>(propagated_vals_);
                for (auto i = std::ptrdiff_t{0}; i < n; ++i) {
                    if (i == p) {
                        m = std::ssize(vals);
                    }
                    // the value to insert
                    auto iv = vals[i] + num;
                    // there are 4 sorted ranges:
                    // - [ib, ip) : values already propagated
                    // - [ip, in) : values previously inserted
                    // - [in, im) : fresh values from propagated ones
                    // - [im, ie) : fresh values from not yet propagated ones
                    auto const *ib = vals.begin();
                    auto const *ip = std::next(ib, p);
                    auto const *in = std::next(ib, n);
                    auto const *im = std::next(ib, m);
                    if (!std::binary_search(ib, ip, iv) && !std::binary_search(ip, in, iv) &&
                        !std::binary_search(in, im, iv) && vals.back() != iv) {
                        vals.emplace_back(std::move(iv));
                    }
                }
                // sort the range [ip, ie]
                auto *ib = vals.begin();
                auto *ie = vals.end();
                std::inplace_merge(std::next(ib, n), std::next(ib, m), ie);
                std::inplace_merge(std::next(ib, p), std::next(ib, n), ie);
            }
        }
    }
}

auto AtomAssignAggr::todo_values() -> std::variant<NumberSpan, SymbolSpan> {
    return std::visit(
        [p = static_cast<std::ptrdiff_t>(propagated_vals_)](auto const &x) -> std::variant<NumberSpan, SymbolSpan> {
            return std::span{std::next(x.begin(), p), x.end()};
        },
        values_);
}

void AtomAssignAggr::add_elem(size_t idx) {
    elems_.emplace_back(idx);
}

auto AtomAssignAggr::elems() const -> std::span<size_t const> {
    return std::span{elems_.begin(), elems_.end()};
}

auto AtomAssignAggr::num_values_() const -> size_t {
    return std::visit([](auto const &x) { return x.size(); }, values_);
}

auto AtomAssignAggr::enqueue() -> bool {
    if (!enqueued_ && (propagated_ < elems_.size() || propagated_vals_ < num_values_())) {
        enqueued_ = true;
        return true;
    }
    return false;
}

void AtomAssignAggr::dequeue() {
    assert(enqueued_);
    // NOTE: the symbols of minimum and maximum aggregates are always sorted
    // w.r.t. the order of the aggregate function, which is descending for
    // maximum aggregates, and must not be sorted ascending here
    if (auto *vals = std::get_if<Util::small_vector<Number>>(&values_); vals != nullptr) {
        std::ranges::sort(*vals);
    }
    propagated_vals_ = num_values_();
    propagated_ = elems_.size();
    enqueued_ = false;
}

auto AtomAssignAggr::todo() -> std::span<size_t const> {
    return std::span{elems_.begin() + static_cast<std::ptrdiff_t>(propagated_), elems_.end()};
}

// definition of BaseAssignAggr

auto BaseAssignAggr::add(size_t idx, Symbol val) -> bool {
    return derived_.emplace(Key{idx, val}, invalid_offset).second;
}

auto BaseAssignAggr::size() const -> size_t {
    return derived_.size();
}

auto BaseAssignAggr::index(Key sym) const -> size_t {
    return derived_.find(sym) - derived_.begin();
}

auto BaseAssignAggr::nth(size_t i) const -> AtomSet::const_iterator {
    return derived_.nth(i);
}

auto BaseAssignAggr::nth(size_t i) -> AtomSet::iterator {
    return derived_.nth(i);
}

auto BaseAssignAggr::atoms() -> AtomMap & {
    return atoms_;
}

auto BaseAssignAggr::derived() -> AtomSet & {
    return derived_;
}

// definition of AtomKeyAssignAggr

// NOLINTBEGIN

class AtomKeyAssignAggr {
  private:
    struct priv_tag {};

  public:
    AtomKeyAssignAggr([[maybe_unused]] priv_tag tag, Assignment &ass, VariableVec const &global) {
        auto *it = syms_;
        for (auto const &var : global) {
            *it++ = ass[var].value();
        }
    }

    static void construct(auto &mbr, Assignment &ass, VariableVec const &global, AtomKeyAssignAggr *&target) {
        auto n = global.size() * sizeof(Symbol);
        if (target == nullptr) {
            target = static_cast<AtomKeyAssignAggr *>(mbr.allocate(n, alignof(AtomKeyAssignAggr)));
        } else {
            std::destroy_at(target);
        }
        std::construct_at(target, priv_tag{}, ass, global);
    }

    auto syms() -> Symbol const * { return syms_; }

  private:
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    Symbol syms_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
};

// NOLINTEND

namespace {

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

//! Print a non-ground representation of an assignment aggregate.
void print_aggr(std::ostream &out, AggregateFunction fun, VariableVec const &global, Term const &term, size_t index) {
    out << fun << "(" << Util::p_range(global, [](std::ostream &out, auto var) { out << "X_" << var; }) << ")";
    if (index != stratified_index) {
        out << "[" << index << "]";
    }
    out << " = " << term;
}

//! Print the head of an aggregate element.
void print_elem_head(std::ostream &out, VariableVec const &global, UTermVec const &tuple) {
    auto p_var = [](std::ostream &out, auto const &x) { out << "X_" << x; };
    auto p_term = [](std::ostream &out, auto const &x) { out << *x; };
    out << "#elem(g(" << Util::p_range(global, p_var) << "),t(" << Util::p_range(tuple, p_term) << "))";
}

} // namespace

// definition of StateAssignAggr

auto StateAssignAggr::global() const -> VariableVec const & {
    return global_;
}

auto StateAssignAggr::term() const -> Term const & {
    return *term_;
}

auto StateAssignAggr::fun() const -> AggregateFunction {
    return fun_;
}

auto StateAssignAggr::index() const -> size_t {
    return index_;
}

auto StateAssignAggr::propagate(SymbolStore &store) -> bool {
    bool res = false;
    for (auto atom_idx : queue_) {
        auto it = base_.atoms().nth(atom_idx);
        auto &state = it.value();
        for (auto elem_idx : state.todo()) {
            assert(elem_idx < tuples_.size());
            auto elem = tuples_.nth(elem_idx);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay)
            state.accumulate(fun_, elem.key()->span(), elem->second.empty());
#ifdef DEBUG_AGGR
            std::cerr << "accumulate: a: " << atom_idx << " e: " << elem_idx << " t:";
            for (auto const &val : elem.key()->span()) {
                std::cerr << " " << val;
            }
            if (elem->second.empty()) {
                std::cerr << " [f]";
            }
            std::cerr << "\n";
#endif
        }

        std::visit(
            [&, this]<class T>(T const &values) {
                for (auto const &val : values) {
                    if constexpr (Util::matches<typename T::value_type, Number>) {
                        res = base().add(atom_idx, store.num_ref(val)) || res;
                    } else {
                        res = base().add(atom_idx, val) || res;
                    }
#ifdef DEBUG_AGGR
                    std::cerr << "propagate: a: " << atom_idx << " v: " << val << (state.is_fact() ? " [f]" : "")
                              << "\n";
#endif
                }
            },
            state.todo_values());
        state.dequeue();
    }
    queue_.clear();
    return res;
}

void StateAssignAggr::enqueue_(AtomMap::iterator it) {
    if (auto &state = it.value(); state.enqueue()) {
        queue_.emplace_back(atom_index(it));
    }
}

auto StateAssignAggr::insert_atom(EvalContext const &ctx) -> std::pair<AtomMap::iterator, bool> {
    AtomKeyAssignAggr::construct(*mbr_, ctx.ass(), global_, atom_key_);
    auto [it, ins] = base_.atoms().try_emplace(atom_key_->syms(), fun_);
    if (ins) {
        atom_key_ = nullptr;
        enqueue_(it);
    }
    return {it, ins};
}

void StateAssignAggr::insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmAssignAggrElem &elem) {
    if (ElementKeyBdAggr::construct(*mbr_, ctx, fun_, atom_index(it), elem.tuple_, elem.logged_, elem.key_)) {
        auto [jt, jns] = tuples_.try_emplace(elem.key_);
        if (jns) {
            elem.key_ = nullptr;
            it.value().add_elem(jt - tuples_.begin());
            enqueue_(it);
        }

        auto [cond_id, fact] = elem.get_cond_(ctx);
        // we use an empty vector to indicate that one of the conditions is fact
        if (fact) {
            jt.value().clear();
        } else if (jns || !jt.value().empty()) {
            add_cond(jt.value(), cond_id);
        }
    }
}

auto StateAssignAggr::atom_index(AtomMap::iterator it) -> size_t {
    return it - base_.atoms().begin();
}

void StateAssignAggr::print(std::ostream &out, bool print_index) const {
    print_aggr(out, fun_, global_, *term_, print_index ? index_ : stratified_index);
}

auto StateAssignAggr::base() -> BaseAssignAggr & {
    return base_;
}

void StateAssignAggr::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    std::vector<std::pair<SymbolSpan, std::span<size_t const>>> elems;
    std::vector<std::pair<Relation, Symbol>> guards;
    for (auto const &[key, uid] : base_.derived()) {
        if (uid != invalid_offset) {
            auto &atom = base_.atoms().nth(key.first).value();
            elems.clear();
            guards.clear();
            for (auto const &elem_idx : atom.elems()) {
                auto const &[tuple, conds] = *tuples_.nth(elem_idx);
                elems.emplace_back(tuple->span(), conds);
            }
            guards.emplace_back(Relation::equal, key.second);
            out.bd_aggr(uid, fun_, elems, guards);
        }
    }
}

// definition of MatchAssignAggr

auto MatchAssignAggr::vars() const -> VariableSet {
    VariableSet res{state_->global().begin(), state_->global().end()};
    state_->term().vars(res);
    return res;
}

auto MatchAssignAggr::signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind) const
    -> VariableVec {
    static_cast<void>(this);
    return {bound.begin(), bound.end()};
}

auto MatchAssignAggr::match(EvalContext const &ctx, Key key) const -> bool {
    auto &ass = ctx.ass();
    auto const *sym = state().base().atoms().nth(key.first).key();
    for (auto var : state_->global()) {
        if (auto &opt = ass[var]; opt) {
            if (*opt != *sym) {
                return false;
            }
        } else {
            ass[var] = *sym;
        }
        sym = std::next(sym);
    }
    return state().term().match(ctx, key.second);
}

auto MatchAssignAggr::eval(EvalContext const &ctx) const -> std::optional<Key> {
    eval_.clear();
    for (auto var : state_->global()) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        eval_.emplace_back(ctx.ass()[var].value());
    }
    auto &atoms = state().base().atoms();
    auto it = atoms.find(eval_.data());
    if (it == atoms.end()) {
        // It is fine to return nullopt here because assignment aggregates can
        // only occur positively in rule bodies. Hence, failure to evaluate
        // here corresponds to not matching.
        return std::nullopt;
    }
    auto sym = state().term().eval(ctx);
    if (!sym) {
        return std::nullopt;
    }
    return std::make_optional<Key>(state().atom_index(it), *sym);
}

auto operator<<(std::ostream &out, MatchAssignAggr const &m) -> std::ostream & {
    m.state_->print(out, false);
    return out;
}

auto MatchAssignAggr::state() const -> StateAssignAggr & {
    return *state_;
}

// definition of LitAssignAggr

void LitAssignAggr::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::depend) {
        vars.insert(state().global().begin(), state().global().end());
        state().term().vars(vars);
    }
}

auto LitAssignAggr::do_domain() const -> bool {
    return false;
}

auto LitAssignAggr::do_single_pass() const -> bool {
    return false;
}

auto LitAssignAggr::do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                               std::vector<bool> const &bound) -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    auto &match = static_cast<MatchAssignAggr &>(*this);
    auto index = std::optional<size_t>{};
    if (type == MatcherType::new_atoms) {
        index = state().index();
    }
    return {make_atom_matcher(mbr, bound, state().base(), match, type, offset_), index};
}

auto LitAssignAggr::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // Note: at the time of score computation the aggregate is still empty.
    // Since we decided to split earlier, matching them should always be
    // better than using their body prefix.
    return 0;
}

auto LitAssignAggr::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitAssignAggr::do_print(std::ostream &out) const {
    state().print(out, true);
}

auto LitAssignAggr::do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool {
    // NOTE: further elements might be derived, so aggregates are never facts
    auto &state_elem = state().base().nth(offset_).value();
    state_elem = out.delayed(Sign::none, state_elem != invalid_offset ? std::make_optional(state_elem) : std::nullopt);
    return true;
}

auto LitAssignAggr::do_copy() const -> ULit {
    return std::make_unique<LitAssignAggr>(state());
}

auto LitAssignAggr::do_hash() const -> size_t {
    // NOLINTNEXTLINE
    return Util::value_hash(reinterpret_cast<uintptr_t>(this));
}

auto LitAssignAggr::do_equal_to(Lit const &other) const -> bool {
    return this == &other;
}

// definition of StmAssignAggrElem

auto StmAssignAggrElem::do_body() const -> ULitVec const & {
    return body_;
}

auto StmAssignAggrElem::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    return res;
}

auto StmAssignAggrElem::do_is_important(size_t index) const -> bool {
    // Only the literals gathered by do_important and the ones in the
    // condition are important. The remaining ones in the body can be
    // backtracked.
    return index < num_cond_;
}

void StmAssignAggrElem::do_init(size_t gen) {
    state_->base().ensure(gen);
}

auto StmAssignAggrElem::get_cond_(EvalContext const &ctx) -> std::pair<size_t, bool> {
    auto fact = output_lits(ctx, std::span{body_}.first(num_cond_), ctx.out().cond());
    return {ctx.out().cond_id(), fact};
}

auto StmAssignAggrElem::do_report(EvalContext const &ctx) -> bool {
    auto it = state_->insert_atom(ctx).first;
    state_->insert_elem(ctx, it, *this);
    return true;
}

void StmAssignAggrElem::do_propagate(SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    // This is called after all statements on the current priority have
    // been processed. Thus, all element aggregation rules have been
    // processed. Here, aggregates that can match are added to the base and
    // are enqueued.
    if (state_->propagate(store)) {
        queue.propagate(state_->index());
    }
}

auto StmAssignAggrElem::do_priority() const -> size_t {
    return priority_;
}

void StmAssignAggrElem::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_);
}

void StmAssignAggrElem::do_print(std::ostream &out) const {
    out << priority_ << ": ";
    print_head(out);
    out << "[" << state_->index() << "]";
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of StateAssignAggrStrat

auto StateAssignAggrStrat::global() const -> VariableVec const & {
    return global_;
}

auto StateAssignAggrStrat::term() const -> Term const & {
    return *term_;
}

auto StateAssignAggrStrat::domain() const -> bool {
    return domain_;
}

auto StateAssignAggrStrat::add(EvalContext const &ctx) -> bool {
    AtomKeyAssignAggr::construct(*mbr_, ctx.ass(), global_, atom_key_);
    auto [it, ins] = atoms_.try_emplace(atom_key_->syms());
    if (ins) {
        atom_key_ = nullptr;
    }
    current_ = it - atoms_.begin();
    return ins;
}

auto StateAssignAggrStrat::current() const -> size_t {
    return current_;
}

auto StateAssignAggrStrat::atom(size_t index) const -> AtomAssignAggrStrat const & {
    return atoms_.nth(index)->second;
}

void StateAssignAggrStrat::add_elem(EvalContext const &ctx, ElemAssignAggrStrat &elem) {
    // NOTE: a key that was not inserted is reused if it is large enough
    if (elem_key_ != nullptr && elem_key_size_ < elem.tuple_.size()) {
        elem_key_ = nullptr;
    }
    if (elem_key_ == nullptr) {
        elem_key_size_ = elem.tuple_.size();
    }
    if (!ElementKeyBdAggr::construct(elem_mbr_, ctx, fun_, 0, elem.tuple_, elem.logged_, elem_key_)) {
        return;
    }
    // NOTE: the elements of domain aggregates are facts; minimum and maximum
    // aggregates do not have to identify duplicate tuples then
    if (domain_ && (fun_ == AggregateFunction::min || fun_ == AggregateFunction::max)) {
        values_.accumulate(fun_, elem_key_->span(), true);
        return;
    }
    auto [it, ins] = elems_.try_emplace(elem_key_);
    if (ins) {
        elem_key_ = nullptr;
    }
    auto &conds = it.value();
    // NOTE: an empty vector indicates that one of the conditions is a fact
    if (domain_ || (!ins && conds.empty())) {
        return;
    }
    if (!output_lits(ctx, elem.cond_, ctx.out().cond())) {
        add_cond(conds, ctx.out().cond_id());
        return;
    }
    conds.clear();
}

void StateAssignAggrStrat::derive(SymbolStore &store) {
    for (auto const &[key, conds] : elems_) {
        values_.accumulate(fun_, key->span(), conds.empty());
    }
    auto values = std::visit(
        [&store](auto vals) {
            auto res = std::vector<Symbol>{};
            res.reserve(vals.size());
            for (auto const &val : vals) {
                if constexpr (Util::matches<typename decltype(vals)::value_type, Number>) {
                    res.emplace_back(store.num_ref(val));
                } else {
                    res.emplace_back(val);
                }
            }
            return res;
        },
        values_.todo_values());
    // NOTE: values are sorted w.r.t. the aggregate function, which is
    // descending for maximum aggregates
    std::ranges::sort(values);
    auto elems = std::vector<AtomAssignAggrStrat::Elem>{};
    if (values.size() > 1) {
        // NOTE: the tuples are copied because the keys are released below
        elems.reserve(elems_.size());
        for (auto jt = elems_.begin(), je = elems_.end(); jt != je; ++jt) {
            auto tuple = jt.key()->span();
            auto *syms = static_cast<Symbol *>(mbr_->allocate(tuple.size() * sizeof(Symbol), alignof(Symbol)));
            std::ranges::uninitialized_copy(tuple, std::span{syms, tuple.size()});
            elems.emplace_back(SymbolSpan{syms, tuple.size()}, std::move(jt.value()));
        }
    }
    atoms_.nth(current_).value().derive(std::move(values), std::move(elems));
    elems_.clear();
    elem_key_ = nullptr;
    elem_mbr_.release();
    values_ = AtomAssignAggr{fun_};
}

auto StateAssignAggrStrat::output_lit(EvalContext const &ctx, size_t index, size_t value, OutputLit &out) -> bool {
    auto &atom = atoms_.nth(index).value();
    if (atom.fact()) {
        return false;
    }
    if (auto uid = atom.uid(value); uid) {
        std::ignore = out.delayed(Sign::none, uid);
        return true;
    }
    auto uid = out.delayed(Sign::none, std::nullopt);
    out_elems_.clear();
    for (auto const &[tuple, conds] : atom.elems()) {
        out_elems_.emplace_back(tuple, conds);
    }
    out_guards_.clear();
    out_guards_.emplace_back(Relation::equal, atom.values()[value]);
    ctx.out().bd_aggr(uid, fun_, out_elems_, out_guards_);
    atom.define(value, uid);
    return true;
}

void StateAssignAggrStrat::print(std::ostream &out) const {
    print_aggr(out, fun_, global_, *term_, stratified_index);
}

void StateAssignAggrStrat::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store,
                                  [[maybe_unused]] OutputStm &out) {
}

// definition of ElemAssignAggrStrat

auto ElemAssignAggrStrat::cond() const -> ULitVec const & {
    return cond_;
}

auto ElemAssignAggrStrat::important() const -> VariableSet {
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

auto ElemAssignAggrStrat::do_report(EvalContext const &ctx) -> bool {
    state_->add_elem(ctx, *this);
    return true;
}

auto ElemAssignAggrStrat::do_priority() const -> size_t {
    return 0;
}

void ElemAssignAggrStrat::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_);
}

// definition of LitAssignAggrStrat

namespace {

class MatcherAssignAggrStrat : public Matcher {
  public:
    MatcherAssignAggrStrat(StateAssignAggrStrat &state, std::vector<Instantiator> insts, VariableVec free,
                           size_t &offset, size_t &value)
        : state_{&state}, insts_{std::move(insts)}, free_{std::move(free)}, offset_{&offset}, value_{&value} {}

  private:
    void do_init(InstantiationContext const &ctx, size_t gen) override {
        for (auto &inst : insts_) {
            inst.init(ctx, gen);
        }
    }
    void do_match(EvalContext const &ctx) override {
        if (state_->add(ctx)) {
            CLINGO_REPORT(ctx.log(), trace) << "<<< begin nested instantiation";
            for (auto &inst : insts_) {
                inst.bind(ctx.ass(), state_->global());
                std::ignore = inst.instantiate(ctx.log(), ctx.store(), ctx.out(), nullptr);
            }
            CLINGO_REPORT(ctx.log(), trace) << ">>> end nested instantiation";
            state_->derive(ctx.store());
        }
        *offset_ = state_->current();
        auto values = state_->atom(*offset_).values();
        begin_ = 0;
        end_ = 0;
        if (!free_.empty()) {
            end_ = values.size();
        } else if (auto val = state_->term().eval(ctx); val) {
            // NOTE: when used as a check, the value is looked up directly
            if (auto it = std::ranges::lower_bound(values, *val); it != values.end() && *it == *val) {
                begin_ = it - values.begin();
                end_ = begin_ + 1;
            }
        }
    }
    [[nodiscard]] auto do_next(EvalContext const &ctx) -> bool override {
        auto values = state_->atom(*offset_).values();
        while (begin_ < end_) {
            for (auto const &var : free_) {
                ctx.ass()[var] = std::nullopt;
            }
            auto index = begin_++;
            if (state_->term().match(ctx, values[index])) {
                *value_ = index;
                return true;
            }
        }
        return false;
    }
    void do_print(std::ostream &out) const override { state_->print(out); }

    StateAssignAggrStrat *state_;
    InstantiatorVec insts_;
    VariableVec free_;
    size_t *offset_;
    size_t *value_;
    size_t begin_ = 0;
    size_t end_ = 0;
};

} // namespace

void LitAssignAggrStrat::do_vars(VariableSet &vars, VarSelectMode mode) const {
    switch (mode) {
        case VarSelectMode::all: {
            vars.insert(state_->global().begin(), state_->global().end());
            state_->term().vars(vars);
            break;
        }
        case VarSelectMode::provide: {
            state_->term().vars(vars, true);
            break;
        }
        case VarSelectMode::depend: {
            vars.insert(state_->global().begin(), state_->global().end());
            break;
        }
    }
}

auto LitAssignAggrStrat::do_domain() const -> bool {
    return state_->domain();
}

auto LitAssignAggrStrat::do_single_pass() const -> bool {
    return true;
}

auto LitAssignAggrStrat::do_functional() const -> bool {
    return true;
}

auto LitAssignAggrStrat::do_matcher(std::pmr::monotonic_buffer_resource &mbr, [[maybe_unused]] MatcherType type,
                                    std::vector<bool> const &bound) -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    value_ = invalid_offset;
    auto lin = Linearizer{mbr, EstimateFunction::average, EstimateSelector::pred, AssignmentHeuristic{}};
    auto queue = Queue{};
    lin.start(queue);
    for (auto &elem : elems_) {
        lin.prepare(elem, elem.cond(), elem.important(), state_->global());
    }
    auto free = VariableSet{};
    state_->term().vars(free, true);
    erase_if(free, [&bound](auto const &var) { return bound[var]; });
    return {std::make_unique<MatcherAssignAggrStrat>(*state_, queue.release(), free.release(), offset_, value_),
            std::nullopt};
}

auto LitAssignAggrStrat::do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const -> double {
    // NOTE: the nested instantiation runs once per assignment of the global
    // variables and yields few values, so binding the assigned term is cheap;
    // as a check, the literal is placed after all literals binding variables
    // like other nested instantiations
    auto vars = VariableSet{};
    state_->term().vars(vars);
    return std::ranges::all_of(vars, [&bound](auto var) { return bound[var]; }) ? std::numeric_limits<double>::max()
                                                                                : 0;
}

auto LitAssignAggrStrat::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitAssignAggrStrat::do_print(std::ostream &out) const {
    state_->print(out);
}

auto LitAssignAggrStrat::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    assert(offset_ != invalid_offset && value_ != invalid_offset);
    return state_->output_lit(ctx, offset_, value_, out);
}

auto LitAssignAggrStrat::do_copy() const -> ULit {
    return std::make_unique<LitAssignAggrStrat>(*state_, elems_);
}

auto LitAssignAggrStrat::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(state_));
}

auto LitAssignAggrStrat::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitAssignAggrStrat const *>(&other);
    return x != nullptr && state_ == x->state_;
}

} // namespace CppClingo::Ground
