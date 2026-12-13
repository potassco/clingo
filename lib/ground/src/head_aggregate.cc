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

// definition of StateHdAggr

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
    return base_indices(bases_);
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
                        head = find_base(bases_, sym)
                                   .add(sym, StateAtom::derived, [&out] { return out.uid(); })
                                   .first.value()
                                   .id;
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
    propagate_bases(bases_, queue);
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

auto StateHdAggr::head_is_fact_(Symbol sym) -> bool {
    return sym.signature() && find_base(bases_, sym).is_fact(sym);
}

void StateHdAggr::enqueue_(AtomMap::iterator it) {
    if (auto &state = it.value(); state.enqueue()) {
        queue_.emplace_back(atom_index_(it));
    }
}

auto StateHdAggr::insert_atom(EvalContext const &ctx) -> std::optional<AtomMap::iterator> {
    if (!AtomKeyAggr::construct(mbr_, ctx, global_, guards_, atom_key_)) {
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
    if (!construct_elem_key(mbr_, ctx, fun_, atom_index_(it), elem.tuple_, elem.logged_, true, elem.elem_key_)) {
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

void StateHdAggr::mark(SymbolCollector &gc) const {
    // NOTE: the keys hold the values of the global variables followed by the
    // values of the guards
    auto n = global_.size() + guards_.size();
    for (auto const &[key, atom] : base_.atoms()) {
        mark_symbols(gc, {key, n});
    }
    for (auto const &[key, conds] : tuples_) {
        mark_symbols(gc, key->span());
        for (auto const &cond : conds) {
            gc.mark(std::get<0>(cond));
        }
    }
    base_.mark_context(gc);
}

} // namespace CppClingo::Ground
