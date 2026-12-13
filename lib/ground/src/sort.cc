#include <clingo/ground/sort.hh>

#include <clingo/util/print.hh>

namespace CppClingo::Ground {

// definition of AtomSortAggr

void AtomSortAggr::accumulate(Symbol sym, bool fact) {
    // NOTE: each element is accumulated once
    [[maybe_unused]] auto ins = values_.try_emplace(sym, ValueState{fact, false}).second;
    assert(ins);
    dirty_ = true;
}

void AtomSortAggr::todo_pairs(SymbolStore &store, Pairs &pairs) {
    for (auto it = values_.begin(); it != values_.end(); ++it) {
        auto &[sym, state] = *it;
        if (!state.propagated) {
            for (auto jt = std::next(it); jt != values_.end(); ++jt) {
                auto &[jsym, jstate] = *jt;
                if (jstate.propagated) {
                    pairs.emplace_back(store.tup_ref(std::array{sym, jsym}));
                }
                if (jstate.fact) {
                    break;
                }
            }
            for (auto jt = std::make_reverse_iterator(it); jt != values_.rend(); ++jt) {
                auto &[jsym, jstate] = *jt;
                pairs.emplace_back(store.tup_ref(std::array{jsym, sym}));
                if (jstate.fact) {
                    break;
                }
            }
            state.propagated = true;
        }
    }
}

void AtomSortAggr::add_elem(size_t idx) {
    dirty_ = true;
    elems_.emplace_back(idx);
}

auto AtomSortAggr::elems() const -> std::span<size_t const> {
    return std::span{elems_.begin(), elems_.end()};
}

auto AtomSortAggr::enqueue() -> bool {
    if (!enqueued_ && dirty_) {
        enqueued_ = true;
        return true;
    }
    return false;
}

void AtomSortAggr::dequeue() {
    assert(enqueued_);
    propagated_elems_ = std::ssize(elems_);
    enqueued_ = false;
    dirty_ = false;
}

auto AtomSortAggr::todo_elems() -> std::span<size_t const> {
    // NOLINTNEXTLINE
    auto ib = std::next(elems_.begin(), static_cast<std::ptrdiff_t>(propagated_elems_));
    return std::span{ib, elems_.end()};
}

// definition of BaseSortAggr

auto BaseSortAggr::add(size_t idx, Symbol val) -> bool {
    return derived_.emplace(Key{idx, val}, invalid_offset).second;
}

auto BaseSortAggr::size() const -> size_t {
    return derived_.size();
}

auto BaseSortAggr::index(Key sym) const -> size_t {
    return derived_.find(sym) - derived_.begin();
}

auto BaseSortAggr::nth(size_t i) const -> AtomSet::const_iterator {
    return derived_.nth(i);
}

auto BaseSortAggr::nth(size_t i) -> AtomSet::iterator {
    return derived_.nth(i);
}

auto BaseSortAggr::atoms() -> AtomMap & {
    return atoms_;
}

auto BaseSortAggr::derived() -> AtomSet & {
    return derived_;
}

// definition of StateSortAggr

namespace {

//! Print a non-ground representation of a sort aggregate.
void print_sort(std::ostream &out, VariableVec const &global, Term const &term, size_t index) {
    out << "#sort(" << Util::p_range(global, [](std::ostream &out, auto var) { out << "X_" << var; }) << ")";
    if (index != stratified_index) {
        out << "[" << index << "]";
    }
    out << " = " << term;
}

} // namespace

auto StateSortAggr::global() const -> VariableVec const & {
    return global_;
}

auto StateSortAggr::term() const -> Term const & {
    return *term_;
}

auto StateSortAggr::index() const -> size_t {
    return index_;
}

auto StateSortAggr::propagate(SymbolStore &store) -> bool {
    bool res = false;
    for (auto atom_idx : queue_) {
        auto it = base_.atoms().nth(atom_idx);
        auto &state = it.value();
        for (auto elem_idx : state.todo_elems()) {
            assert(elem_idx < tuples_.size());
            auto elem = tuples_.nth(elem_idx);
            state.accumulate(elem.key().second, elem->second.empty());
        }

        pairs_.clear();
        state.todo_pairs(store, pairs_);
        for (auto const &pair : pairs_) {
            res = base_.add(atom_idx, pair) || res;
        }
        state.dequeue();
    }
    queue_.clear();
    return res;
}

void StateSortAggr::enqueue_(AtomMap::iterator it) {
    if (auto &state = it.value(); state.enqueue()) {
        queue_.emplace_back(atom_index(it));
    }
}

auto StateSortAggr::insert_atom(EvalContext const &ctx) -> AtomMap::iterator {
    AtomKeyAssignAggr::construct(mbr_, ctx.ass(), global_, atom_key_);
    auto [it, ins] = base_.atoms().try_emplace(atom_key_->syms());
    if (ins) {
        atom_key_ = nullptr;
    }
    return it;
}

void StateSortAggr::insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmSortAggrElem &elem) {
    auto jt = elem.tuple_.begin();
    auto ie = elem.tuple_.end();
    if (jt == ie) {
        return;
    }
    auto sym = (*jt)->eval(ctx);
    if (!sym) {
        return;
    }
    for (++jt; jt != ie; ++jt) {
        if (!(*jt)->eval(ctx)) {
            return;
        }
    }
    auto [kt, kns] = tuples_.try_emplace(std::pair{atom_index(it), *sym});
    if (kns) {
        it.value().add_elem(kt - tuples_.begin());
        enqueue_(it);
    }

    // NOTE: a tuple is accumulated once, so a condition that becomes a fact
    // later does not update what was derived from the tuple; this is sound
    // because the derived information only overapproximates, at worst some
    // fact is missed or some value is derived that cannot hold
    std::ignore = update_conds(kt.value(), kns, [&] { return elem.get_cond_(ctx); });
}

auto StateSortAggr::atom_index(AtomMap::iterator it) -> size_t {
    return it - base_.atoms().begin();
}

void StateSortAggr::print(std::ostream &out, bool print_index) const {
    print_sort(out, global_, *term_, print_index ? index_ : stratified_index);
}

auto StateSortAggr::base() -> BaseSortAggr & {
    return base_;
}

void StateSortAggr::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    std::vector<std::pair<Symbol, std::span<size_t const>>> elems;
    // NOTE: the pairs of an aggregate are mostly derived together, so its
    // elements are only gathered and sorted when the aggregate changes; each
    // pair then outputs the elements between its values
    auto current = invalid_offset;
    auto value = [](auto const &elem) { return elem.first; };
    for (auto const &[key, uid] : base_.derived()) {
        if (uid != invalid_offset) {
            if (key.first != current) {
                current = key.first;
                elems.clear();
                auto it = base_.atoms().nth(current);
                for (auto const &elem_idx : it->second.elems()) {
                    auto const &[tuple, conds] = *tuples_.nth(elem_idx);
                    elems.emplace_back(tuple.second, conds);
                }
                std::ranges::sort(elems, std::less{}, value);
            }
            auto args = key.second.args();
            auto ib = std::ranges::lower_bound(elems, args[0], std::less{}, value);
            auto ie = std::ranges::upper_bound(ib, elems.end(), args[1], std::less{}, value);
            out.bd_sort(uid, std::span{ib, ie}, key.second);
        }
    }
}

// definition of MatchSortAggr

auto MatchSortAggr::vars() const -> VariableSet {
    VariableSet res{state_->global().begin(), state_->global().end()};
    state_->term().vars(res);
    return res;
}

auto MatchSortAggr::signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind) -> VariableVec {
    return {bound.begin(), bound.end()};
}

auto MatchSortAggr::match(EvalContext const &ctx, Key key) const -> bool {
    auto &ass = ctx.ass();
    auto const *sym = state().base().atoms().nth(key.first).key();
    for (auto var : state_->global()) {
        // NOTE: the matchers unbind all variables of the literal before matching
        assert(!ass[var].has_value());
        ass[var] = *sym;
        sym = std::next(sym);
    }
    return state().term().match(ctx, key.second);
}

auto MatchSortAggr::eval(EvalContext const &ctx) const -> std::optional<Key> {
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

auto operator<<(std::ostream &out, MatchSortAggr const &m) -> std::ostream & {
    m.state_->print(out, false);
    return out;
}

auto MatchSortAggr::state() const -> StateSortAggr & {
    return *state_;
}

// definition of LitSortAggr

void LitSortAggr::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::depend) {
        vars.insert(state().global().begin(), state().global().end());
        state().term().vars(vars, mode == VarSelectMode::provide);
    }
}

auto LitSortAggr::do_domain() const -> bool {
    return false;
}

auto LitSortAggr::do_single_pass() const -> bool {
    return false;
}

auto LitSortAggr::do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type, std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    auto &match = static_cast<MatchSortAggr &>(*this);
    auto index = std::optional<size_t>{};
    if (type == MatcherType::new_atoms) {
        index = state().index();
    }
    return {make_atom_matcher(mbr, bound, state().base(), match, type, offset_), index};
}

auto LitSortAggr::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // Note: at the time of score computation the aggregate is still empty.
    // Since we decided to split earlier, matching them should always be
    // better than using their body prefix.
    return 0;
}

auto LitSortAggr::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitSortAggr::do_print(std::ostream &out) const {
    state().print(out, true);
}

auto LitSortAggr::do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool {
    // NOTE: further elements might be derived, so aggregates are never facts
    auto &state_elem = state().base().nth(offset_).value();
    state_elem = out.delayed(Sign::none, state_elem != invalid_offset ? std::make_optional(state_elem) : std::nullopt);
    return true;
}

auto LitSortAggr::do_copy() const -> ULit {
    return std::make_unique<LitSortAggr>(state());
}

auto LitSortAggr::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(&state()));
}

auto LitSortAggr::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitSortAggr const *>(&other);
    return x != nullptr && &state() == &x->state();
}

// definition of StmSortAggrElem

auto StmSortAggrElem::do_body() const -> ULitVec const & {
    return body_;
}

auto StmSortAggrElem::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    return res;
}

auto StmSortAggrElem::do_is_important(size_t index) const -> bool {
    // Only the literals gathered by do_important and the ones in the
    // condition are important. The remaining ones in the body can be
    // backtracked.
    return index < num_cond_;
}

void StmSortAggrElem::do_init(size_t gen) {
    state_->base().ensure(gen);
}

auto StmSortAggrElem::get_cond_(EvalContext const &ctx) -> std::pair<size_t, bool> {
    return output_cond(ctx, std::span{body_}.first(num_cond_));
}

auto StmSortAggrElem::do_report(EvalContext const &ctx) -> bool {
    auto it = state_->insert_atom(ctx);
    state_->insert_elem(ctx, it, *this);
    return true;
}

void StmSortAggrElem::do_propagate(SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    // This is called after all statements on the current priority have
    // been processed. Thus, all element aggregation rules have been
    // processed. Here, aggregates that can match are added to the base and
    // are enqueued.
    if (state_->propagate(store)) {
        queue.propagate(state_->index());
    }
}

auto StmSortAggrElem::do_priority() const -> size_t {
    return priority_;
}

void StmSortAggrElem::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_);
}

void StmSortAggrElem::do_print(std::ostream &out) const {
    out << priority_ << ": ";
    print_head(out);
    out << "[" << state_->index() << "]";
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of AtomSortAggrStrat

void AtomSortAggrStrat::derive(std::vector<Pair> pairs, std::vector<Elem> elems) {
    pairs_ = std::move(pairs);
    open_ = std::ranges::count_if(pairs_, [](auto const &pair) { return !pair.fact; });
    if (open_ > 0) {
        elems_ = std::move(elems);
    }
}

auto AtomSortAggrStrat::pairs() const -> std::span<Pair const> {
    return pairs_;
}

auto AtomSortAggrStrat::elems(Pair const &pair) const -> std::span<Elem const> {
    return std::span{elems_}.subspan(pair.first, pair.last - pair.first + 1);
}

auto AtomSortAggrStrat::uid(size_t index) const -> std::optional<size_t> {
    auto uid = pairs_[index].uid;
    return uid != invalid_offset ? std::make_optional(uid) : std::nullopt;
}

void AtomSortAggrStrat::define(size_t index, size_t uid) {
    assert(pairs_[index].uid == invalid_offset && !pairs_[index].fact);
    pairs_[index].uid = uid;
    if (--open_ == 0) {
        elems_ = {};
    }
}

// definition of StateSortAggrStrat

auto StateSortAggrStrat::global() const -> VariableVec const & {
    return global_;
}

auto StateSortAggrStrat::term() const -> Term const & {
    return *term_;
}

auto StateSortAggrStrat::domain() const -> bool {
    return domain_;
}

auto StateSortAggrStrat::add(EvalContext const &ctx) -> bool {
    AtomKeyAssignAggr::construct(mbr_, ctx.ass(), global_, atom_key_);
    auto [it, ins] = atoms_.try_emplace(atom_key_->syms());
    if (ins) {
        atom_key_ = nullptr;
    }
    current_ = it - atoms_.begin();
    return ins;
}

auto StateSortAggrStrat::current() const -> size_t {
    return current_;
}

auto StateSortAggrStrat::atom(size_t index) const -> AtomSortAggrStrat const & {
    return atoms_.nth(index)->second;
}

void StateSortAggrStrat::add_elem(EvalContext const &ctx, ElemSortAggrStrat &elem) {
    // NOTE: elements are identified by their first term; the remaining terms
    // only have to be defined
    auto jt = elem.tuple_.begin();
    auto je = elem.tuple_.end();
    if (jt == je) {
        return;
    }
    auto sym = (*jt)->eval(ctx);
    if (!sym) {
        return;
    }
    for (++jt; jt != je; ++jt) {
        if (!(*jt)->eval(ctx)) {
            return;
        }
    }
    auto [it, ins] = elems_.try_emplace(*sym);
    // NOTE: the conditions of domain aggregates are facts
    if (domain_) {
        return;
    }
    std::ignore = update_conds(it.value(), ins, [&] { return output_cond(ctx, elem.cond_); });
}

void StateSortAggrStrat::derive(SymbolStore &store) {
    auto elems = std::vector<AtomSortAggrStrat::Elem>{};
    elems.reserve(elems_.size());
    for (auto it = elems_.begin(), ie = elems_.end(); it != ie; ++it) {
        elems.emplace_back(it.key(), std::move(it.value()));
    }
    std::ranges::sort(elems, std::less{}, [](auto const &elem) { return elem.first; });
    // NOTE: two values can be consecutive if no fact lies between them; they
    // are consecutive facts if both are facts and no value lies between them;
    // pairs are generated in sorted order
    auto pairs = std::vector<AtomSortAggrStrat::Pair>{};
    for (size_t i = 0, n = elems.size(); i < n; ++i) {
        auto fact_i = elems[i].second.empty();
        for (size_t j = i + 1; j < n; ++j) {
            auto fact_j = elems[j].second.empty();
            pairs.push_back(
                {store.tup_ref(std::array{elems[i].first, elems[j].first}), i, j, fact_i && fact_j && j == i + 1});
            if (fact_j) {
                break;
            }
        }
    }
    // NOTE: binary tuples are ordered by their arguments
    assert(std::ranges::is_sorted(pairs, std::less{}, &AtomSortAggrStrat::Pair::sym));
    atoms_.nth(current_).value().derive(std::move(pairs), std::move(elems));
    elems_.clear();
}

auto StateSortAggrStrat::output_lit(EvalContext const &ctx, size_t index, size_t pair, OutputLit &out) -> bool {
    auto &atom = atoms_.nth(index).value();
    auto const &elem = atom.pairs()[pair];
    if (elem.fact) {
        return false;
    }
    if (auto uid = atom.uid(pair); uid) {
        std::ignore = out.delayed(Sign::none, uid);
        return true;
    }
    auto uid = out.delayed(Sign::none, std::nullopt);
    out_elems_.clear();
    for (auto const &[sym, conds] : atom.elems(elem)) {
        out_elems_.emplace_back(sym, conds);
    }
    ctx.out().bd_sort(uid, out_elems_, elem.sym);
    atom.define(pair, uid);
    return true;
}

void StateSortAggrStrat::print(std::ostream &out) const {
    print_sort(out, global_, *term_, stratified_index);
}

void StateSortAggrStrat::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store,
                                [[maybe_unused]] OutputStm &out) {
}

// definition of ElemSortAggrStrat

auto ElemSortAggrStrat::cond() const -> ULitVec const & {
    return cond_;
}

auto ElemSortAggrStrat::important() const -> VariableSet {
    // NOTE: the global variables are outer ones and the linearizer adds the
    // variables of the literals whose output depends on them
    auto res = VariableSet{};
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    return res;
}

auto ElemSortAggrStrat::do_report(EvalContext const &ctx) -> bool {
    state_->add_elem(ctx, *this);
    return true;
}

auto ElemSortAggrStrat::do_priority() const -> size_t {
    return 0;
}

void ElemSortAggrStrat::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_);
}

// definition of LitSortAggrStrat

namespace {

class MatcherSortAggrStrat : public Matcher {
  public:
    MatcherSortAggrStrat(StateSortAggrStrat &state, std::vector<Instantiator> insts, VariableVec free, size_t &offset,
                         size_t &pair)
        : state_{&state}, insts_{std::move(insts)}, free_{std::move(free)}, offset_{&offset}, pair_{&pair} {}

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
        auto pairs = state_->atom(*offset_).pairs();
        index_ = 0;
        end_ = pairs.size();
        // NOTE: if the assigned term is bound, the pair is looked up
        if (free_.empty()) {
            auto sym = state_->term().eval(ctx);
            if (!sym) {
                end_ = 0;
                return;
            }
            auto [ib, ie] = std::ranges::equal_range(pairs, *sym, std::less{}, &AtomSortAggrStrat::Pair::sym);
            index_ = ib - pairs.begin();
            end_ = ie - pairs.begin();
        }
    }
    [[nodiscard]] auto do_next(EvalContext const &ctx) -> bool override {
        // NOTE: if parts of the assigned term are bound, matching compares
        // them
        auto pairs = state_->atom(*offset_).pairs();
        while (index_ < end_) {
            for (auto const &var : free_) {
                ctx.ass()[var] = std::nullopt;
            }
            auto index = index_++;
            if (state_->term().match(ctx, pairs[index].sym)) {
                *pair_ = index;
                return true;
            }
        }
        return false;
    }
    void do_print(std::ostream &out) const override { state_->print(out); }

    StateSortAggrStrat *state_;
    InstantiatorVec insts_;
    VariableVec free_;
    size_t *offset_;
    size_t *pair_;
    size_t index_ = 0;
    size_t end_ = 0;
};

} // namespace

void LitSortAggrStrat::do_vars(VariableSet &vars, VarSelectMode mode) const {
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

auto LitSortAggrStrat::do_domain() const -> bool {
    return state_->domain();
}

auto LitSortAggrStrat::do_single_pass() const -> bool {
    return true;
}

auto LitSortAggrStrat::do_matcher(std::pmr::monotonic_buffer_resource &mbr, [[maybe_unused]] MatcherType type,
                                  std::vector<bool> const &bound) -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    pair_ = invalid_offset;
    auto lin = Linearizer{mbr, EstimateFunction::average, EstimateSelector::pred, AssignmentHeuristic{}};
    auto queue = Queue{};
    lin.start(queue);
    for (auto &elem : elems_) {
        lin.prepare(elem, elem.cond(), elem.important(), state_->global());
    }
    auto free = VariableSet{};
    state_->term().vars(free, true);
    erase_if(free, [&bound](auto const &var) { return bound[var]; });
    // NOTE: the elements are single-pass, so each yields one instantiator
    auto insts = queue.release();
    assert(insts.size() == elems_.size());
    return {std::make_unique<MatcherSortAggrStrat>(*state_, std::move(insts), free.release(), offset_, pair_),
            std::nullopt};
}

auto LitSortAggrStrat::do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const -> double {
    // NOTE: the nested instantiation runs once per assignment of the global
    // variables, so binding the assigned term is cheap; as a check, the
    // literal is placed after all literals binding variables like other
    // nested instantiations
    auto vars = VariableSet{};
    state_->term().vars(vars);
    return std::ranges::all_of(vars, [&bound](auto var) { return bound[var]; }) ? std::numeric_limits<double>::max()
                                                                                : 0;
}

auto LitSortAggrStrat::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitSortAggrStrat::do_print(std::ostream &out) const {
    state_->print(out);
}

auto LitSortAggrStrat::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    assert(offset_ != invalid_offset && pair_ != invalid_offset);
    return state_->output_lit(ctx, offset_, pair_, out);
}

auto LitSortAggrStrat::do_copy() const -> ULit {
    return std::make_unique<LitSortAggrStrat>(*state_, elems_);
}

auto LitSortAggrStrat::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(state_));
}

auto LitSortAggrStrat::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitSortAggrStrat const *>(&other);
    return x != nullptr && state_ == x->state_;
}

void StateSortAggr::mark(SymbolCollector &gc) const {
    for (auto const &[key, atom] : base_.atoms()) {
        mark_symbols(gc, {key, global_.size()});
        atom.mark(gc);
    }
    for (auto const &[key, index] : base_.derived()) {
        gc.mark(key.second);
    }
    for (auto const &[key, conds] : tuples_) {
        gc.mark(key.second);
    }
    base_.mark_context(gc);
}

void StateSortAggrStrat::mark(SymbolCollector &gc) const {
    // NOTE: the elements of the current aggregate are only used during a
    // nested instantiation, which does not yield to garbage collection
    for (auto const &[key, atom] : atoms_) {
        mark_symbols(gc, {key, global_.size()});
        atom.mark(gc);
    }
}

} // namespace CppClingo::Ground
