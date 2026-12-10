#include <clingo/ground/head_aggregate.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/print.hh>

#include <functional>

namespace CppClingo::Ground {

// definition of AtomHdAggr

auto AtomHdAggr::enqueue() -> bool {
    return enqueue_(!todo().empty() || !updated_.empty());
}

void AtomHdAggr::dequeue() {
    dequeue_();
    updated_.clear();
}

void AtomHdAggr::update_elem(size_t idx) {
    updated_.emplace_back(idx);
}

auto AtomHdAggr::updated() const -> std::span<size_t const> {
    return updated_;
}

// definition of BaseHdAggr

auto BaseHdAggr::add(Symbol const *sym) -> std::pair<AtomMap::iterator, bool> {
    return atoms_.try_emplace(sym);
}

auto BaseHdAggr::size() const -> size_t {
    return atoms_.size();
}

auto BaseHdAggr::index(Symbol const *sym) const -> size_t {
    return atoms_.find(sym) - atoms_.begin();
}

auto BaseHdAggr::nth(size_t i) const -> AtomMap::const_iterator {
    return atoms_.nth(i);
}

auto BaseHdAggr::nth(size_t i) -> AtomMap::iterator {
    return atoms_.nth(i);
}

auto BaseHdAggr::atoms() -> AtomMap & {
    return atoms_;
}

// definition of StateHdAggr

// NOLINTBEGIN

StateHdAggr::ElementKey::ElementKey([[maybe_unused]] priv_tag tag, EvalContext const &ctx, AggregateFunction fun,
                                    size_t atom_idx, UTermVec const &tuple, bool &logged, bool &res)
    : n_{tuple.size() << 1}, atom_idx_{atom_idx} {
    // NOTE: the rewrite drops elements with empty tuples and count
    // aggregates have a weight
    assert(fun != AggregateFunction::count && !tuple.empty());
    auto *it = syms_;
    auto jt = tuple.begin();
    // NOTE: unlike in body aggregates, elements with neutral weights are kept
    // because their heads can still be chosen
    if (auto val = eval_weight(ctx, fun, **jt, logged, true); val) {
        *it = *val;
    } else {
        return;
    }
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

auto StateHdAggr::ElementKey::construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx,
                                        AggregateFunction fun, size_t atom_idx, UTermVec const &tuple, bool &logged,
                                        ElementKey *&target) -> bool {
    if (target == nullptr) {
        auto n = sizeof(ElementKey) + tuple.size() * sizeof(Symbol);
        target = static_cast<ElementKey *>(mbr.allocate(n, alignof(ElementKey)));
    } else {
        std::destroy_at(target);
    }
    bool res = false;
    std::construct_at(target, priv_tag{}, ctx, fun, atom_idx, tuple, logged, res);
    return res;
}

void StateHdAggr::ElementKey::mark_fact() const {
    n_ |= 1;
}

auto StateHdAggr::ElementKey::fact() const -> bool {
    return n_ & 1;
}

auto StateHdAggr::ElementKey::size() const -> size_t {
    return n_ >> 1;
}

auto StateHdAggr::ElementKey::span() const -> SymbolSpan {
    return SymbolSpan{syms_, size()};
}

auto StateHdAggr::ElementKey::hash() const -> size_t {
    return Util::value_hash_combine(size(), atom_idx_, span());
}

auto operator==(StateHdAggr::ElementKey const &a, StateHdAggr::ElementKey const &b) -> bool {
    return a.atom_idx_ == b.atom_idx_ && a.size() == b.size() &&
           std::equal(a.span().begin(), a.span().end(), b.span().begin());
}

// NOLINTEND

auto StateHdAggr::global() const -> VariableVec const & {
    return global_;
}

auto StateHdAggr::guards() const -> GuardVec const & {
    return guards_;
}

auto StateHdAggr::single_pass_body() const -> bool {
    return single_pass_body_;
}

auto StateHdAggr::index() const -> size_t {
    return index_;
}

auto StateHdAggr::indices() const -> std::vector<size_t> {
    std::vector<size_t> res;
    for (auto const &[sig, base, indices] : bases_) {
        res.insert(res.end(), indices.begin(), indices.end());
    }
    std::ranges::sort(res);
    res.erase(std::ranges::unique(res).begin(), res.end());
    return res;
}

auto StateHdAggr::base() -> BaseHdAggr & {
    return base_;
}

void StateHdAggr::propagate(OutputStm &out, Queue &queue) {
    // process enqueued atoms
    for (auto atom_idx : queue_) {
        auto it = base_.nth(atom_idx);
        auto &atom = it.value();
        if (satisfiable_(it)) {
            auto add_heads = [&](size_t elem_idx) {
                for (auto &[sym, head, cond] : tuples_.nth(elem_idx).value()) {
                    if (sym.signature() && head == 0) {
                        head =
                            head_base_(sym).add(sym, StateAtom::derived, [&out] { return out.uid(); }).first.value().id;
                    }
                }
            };
            std::ranges::for_each(atom.todo(), add_heads);
            // NOTE: heads and conditions added to existing elements need heads, too
            std::ranges::for_each(atom.updated(), add_heads);
        }
        atom.dequeue();
    }
    queue_.clear();
    // propagate modified bases
    for (auto const &[sig, base, indices] : bases_) {
        if (!indices.empty() && base->has_update()) {
            for (auto const &index : indices) {
                queue.propagate(index);
            }
        }
    }
}

auto StateHdAggr::satisfiable_(AtomMap::const_iterator it) const -> bool {
    // NOTE: Guards can only prune heads if all elements are known. Otherwise,
    // conditions might depend on the heads. With single-pass conditions, all
    // elements of an atom are known when it is first propagated.
    if (!single_pass_elems_) {
        return true;
    }
    auto bound = BoundAggr{fun_};
    for (auto elem_idx : it->second.elems()) {
        auto elem = tuples_.nth(elem_idx);
        bound.accumulate(fun_, elem.key()->span(), elem.key()->fact());
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    return bound.propagate(guards_, it->first + global_.size()).first;
}

auto StateHdAggr::head_base_(Symbol sym) -> AtomBase & {
    auto sig = sym.signature();
    assert(sig.has_value());
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    auto it = std::ranges::lower_bound(bases_, *sig, std::less<>{},
                                       [](auto const &a) -> decltype(auto) { return std::get<0>(a); });
    assert(it != bases_.end());
    return *std::get<1>(*it);
}

auto StateHdAggr::head_is_fact_(Symbol sym) -> bool {
    return sym.signature() && head_base_(sym).is_fact(sym);
}

void StateHdAggr::enqueue_(AtomMap::iterator it) {
    if (auto &state = it.value(); state.enqueue()) {
        queue_.emplace_back(atom_index_(it));
    }
}

auto StateHdAggr::insert_atom(EvalContext const &ctx) -> std::optional<AtomMap::iterator> {
    if (!AtomKeyAggr::construct(*mbr_, ctx, global_, guards_, atom_key_)) {
        return std::nullopt;
    }
    auto [it, ins] = base_.add(atom_key_->syms());
    if (ins) {
        atom_key_ = nullptr;
    }
    return it;
}

void StateHdAggr::insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmHdAggrElem &elem) {
    auto sym = SymbolStore::sup();
    if (elem.head_ != nullptr) {
        if (auto opt = elem.head_->eval(ctx)) {
            sym = *opt;
        } else {
            return;
        }
    }
    if (!ElementKey::construct(*mbr_, ctx, fun_, atom_index_(it), elem.tuple_, elem.logged_, elem.elem_key_)) {
        return;
    }
    auto [jt, jns] = tuples_.try_emplace(elem.elem_key_);
    if (jns) {
        elem.elem_key_ = nullptr;
    }
    auto [cond_id, fact] = output_cond(ctx, elem.body_);
    // NOTE: tuples with a fact condition and head count for sure, which lets
    // guards prune heads like in a constraint; this is only needed to bound
    // aggregates with single-pass conditions
    if (single_pass_elems_ && fact && (elem.head_ == nullptr || head_is_fact_(sym))) {
        jt.key()->mark_fact();
    }
    // NOTE: an existing entry keeps the id of its head
    auto &conds = jt.value();
    auto key = [](auto const &x) { return std::pair{std::get<0>(x), std::get<2>(x)}; };
    auto *kt = std::ranges::lower_bound(conds, std::pair{sym, cond_id}, std::less{}, key);
    if (kt != conds.end() && key(*kt) == std::pair{sym, cond_id}) {
        return;
    }
    conds.emplace(kt, sym, 0, cond_id);
    auto &atom = it.value();
    if (jns) {
        atom.add_elem(jt - tuples_.begin());
    } else {
        atom.update_elem(jt - tuples_.begin());
    }
    enqueue_(it);
}

auto StateHdAggr::atom_index_(AtomMap::iterator it) -> size_t {
    return it - base_.atoms().begin();
}

void StateHdAggr::print(std::ostream &out, bool print_index) const {
    print_aggr(out, fun_, global_, guards_, print_index ? index_ : stratified_index);
}

void StateHdAggr::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    output_aggr(base_.atoms(), tuples_, global_.size(), guards_,
                [&](size_t uid, auto const &elems, auto const &guards) { out.hd_aggr(uid, fun_, elems, guards); });
}

// definition of StmHdAggr

auto StmHdAggr::do_body() const -> ULitVec const & {
    return body_;
}

auto StmHdAggr::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    return res;
}

void StmHdAggr::do_init(size_t gen) {
    state_->base().ensure(gen);
}

auto StmHdAggr::do_report(EvalContext const &ctx) -> bool {
    if (auto it = state_->insert_atom(ctx)) {
        auto &aggr = it->value();
        output_lits(ctx, body_, ctx.out().body());
        aggr.uid(ctx.out().aggr_rule(aggr.uid()));
    }
    // Note: in principle, it would be possible to detect false head aggregates
    // in the stratified case.
    return true;
}

void StmHdAggr::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    // enqueue the aggregate element statements for propagation
    if (state_->index() != stratified_index && state_->base().has_update()) {
        queue.propagate(state_->index());
    }
}

auto StmHdAggr::do_priority() const -> size_t {
    return priority_;
}

void StmHdAggr::do_print_head(std::ostream &out) const {
    state_->print(out, false);
}

void StmHdAggr::do_print(std::ostream &out) const {
    out << priority_ << ": ";
    state_->print(out, true);
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of StmHdAggrElem

auto StmHdAggrElem::do_body() const -> ULitVec const & {
    return body_;
}

auto StmHdAggrElem::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    if (head_ != nullptr) {
        head_->vars(res);
    }
    return res;
}

void StmHdAggrElem::do_init(size_t gen) {
    if (base_ != nullptr) {
        base_->update(gen);
    }
}

auto StmHdAggrElem::do_report(EvalContext const &ctx) -> bool {
    // NOTE: the body matched the aggregate atom, so it is not looked up again
    assert(lit_->offset() != invalid_offset);
    state_->insert_elem(ctx, state_->base().nth(lit_->offset()), *this);
    return true;
}

void StmHdAggrElem::do_propagate([[maybe_unused]] SymbolStore &store, OutputStm &out, Queue &queue) {
    // This is called after all statements on the current priority have been
    // processed. Thus, all element statements have been processed. Here, the
    // heads derived by the head aggregate are propagated.
    state_->propagate(out, queue);
}

auto StmHdAggrElem::do_priority() const -> size_t {
    return std::numeric_limits<size_t>::max();
}

void StmHdAggrElem::do_print_head(std::ostream &out) const {
    print_elem_head(out, state_->global(), tuple_, head_.get());
}

void StmHdAggrElem::do_print(std::ostream &out) const {
    out << "max: ";
    print_head(out);
    if (auto indices = state_->indices(); !indices.empty()) {
        out << "[" << Util::p_range(indices, ",") << "]";
    }
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of LitHdAggr

void LitHdAggr::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::depend) {
        vars.insert(state().global().begin(), state().global().end());
    }
}

auto LitHdAggr::do_domain() const -> bool {
    // this is an auxiliary literal for binding variables
    return true;
}

auto LitHdAggr::do_single_pass() const -> bool {
    return state().single_pass_body();
}

auto LitHdAggr::do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type, std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    auto &match = static_cast<MatchAggr<StateHdAggr> &>(*this);
    auto index = std::optional<size_t>{};
    if (state().index() != stratified_index && type == MatcherType::new_atoms) {
        index = state().index();
    }
    return {make_atom_matcher(mbr, bound, state().base(), match, type, offset_), index};
}

auto LitHdAggr::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // Note: at the time of score computation the aggregate is still empty.
    // Scoring low should be fine here.
    return 0;
}

auto LitHdAggr::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitHdAggr::do_print(std::ostream &out) const {
    state().print(out, true);
}

auto LitHdAggr::do_output([[maybe_unused]] EvalContext const &ctx, [[maybe_unused]] OutputLit &out) const -> bool {
    return false;
}

auto LitHdAggr::do_copy() const -> ULit {
    // NOTE: element statements reference their literal to get the matched
    // atom, so copies must not end up in their bodies
    return std::make_unique<LitHdAggr>(state());
}

auto LitHdAggr::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(&state()));
}

auto LitHdAggr::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitHdAggr const *>(&other);
    return x != nullptr && &state() == &x->state();
}

} // namespace CppClingo::Ground
