#include <clingo/ground/disjunction.hh>

#include <clingo/util/print.hh>

namespace CppClingo::Ground {

// definition of StateDisjunction

auto StateDisjunction::global() const -> VariableVec const & {
    return global_;
}

auto StateDisjunction::single_pass_body() const -> bool {
    return single_pass_body_;
}

auto StateDisjunction::index() const -> size_t {
    return index_;
}

auto StateDisjunction::indices() const -> std::vector<size_t> {
    return base_indices(bases_);
}

auto StateDisjunction::base() -> BaseDisjunction & {
    return base_;
}

void StateDisjunction::propagate(OutputStm &out, Queue &queue) {
    // process enqueued atoms
    for (auto atom_idx : queue_) {
        auto &atom = base_.nth(atom_idx).value();
        if (!atom.is_fact()) {
            for (auto elem_idx : atom.todo()) {
                auto elem = elems_.nth(elem_idx);
                auto sym = elem.key().first;
                elem.value().first =
                    find_base(bases_, sym).add(sym, StateAtom::derived, [&out] { return out.uid(); }).first.value().id;
            }
        }
        atom.dequeue();
    }
    queue_.clear();
    propagate_bases(bases_, queue);
}

void StateDisjunction::enqueue_(AtomMap::iterator it) {
    if (auto &atom = it.value(); atom.enqueue()) {
        queue_.emplace_back(atom_index_(it));
    }
}

auto StateDisjunction::insert_atom(EvalContext const &ctx) -> AtomMap::iterator {
    // NOTE: without guards, the key can always be constructed
    [[maybe_unused]] auto res = AtomKeyAggr::construct(mbr_, ctx, global_, {}, atom_key_);
    assert(res);
    auto [it, ins] = base_.add(atom_key_->syms());
    if (ins) {
        atom_key_ = nullptr;
    }
    return it;
}

void StateDisjunction::insert_elem(EvalContext const &ctx, AtomMap::iterator it, StmDisjunctionElem &elem) {
    auto sym = elem.head_->eval(ctx);
    if (!sym) {
        return;
    }
    auto [jt, jns] = elems_.try_emplace(ElementKey{*sym, atom_index_(it)});
    auto &atom = it.value();
    if (jns) {
        atom.add_elem(jt - elems_.begin());
        enqueue_(it);
    }
    // NOTE: an element with a fact condition and a fact head makes the
    // disjunction a fact; heads of elements added before stay derived
    if (update_conds(jt.value().second, jns, [&] { return output_cond(ctx, elem.body_); }) &&
        find_base(bases_, *sym).is_fact(*sym)) {
        atom.mark_fact();
    }
}

auto StateDisjunction::atom_index_(AtomMap::iterator it) -> size_t {
    return it - base_.atoms().begin();
}

void StateDisjunction::print(std::ostream &out, bool print_index) const {
    out << "#disjunction(" << Util::p_range(global_, [](std::ostream &out, auto var) { out << "X_" << var; }) << ")";
    if (print_index && index_ != stratified_index) {
        out << "[" << index_ << "]";
    }
}

void StateDisjunction::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    auto elems = std::vector<OutputStm::DisjElem>{};
    for (auto const &[key, atom] : base_.atoms()) {
        if (auto uid = atom.uid(); uid) {
            elems.clear();
            if (atom.is_fact()) {
                elems.emplace_back(SymbolStore::sup(), 0, IndexSpan{});
            } else {
                for (auto const &elem_idx : atom.elems()) {
                    auto const &[head, cond] = *elems_.nth(elem_idx);
                    elems.emplace_back(head.first, cond.first, IndexSpan{cond.second});
                }
            }
            out.disjunction(*uid, elems);
        }
    }
}

// definition of StmDisjunction

auto StmDisjunction::do_body() const -> ULitVec const & {
    return body_;
}

auto StmDisjunction::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    return res;
}

void StmDisjunction::do_init([[maybe_unused]] size_t gen) {
    state_->base().ensure(gen);
}

auto StmDisjunction::do_report(EvalContext const &ctx) -> bool {
    auto &atom = state_->insert_atom(ctx).value();
    output_lits(ctx, body_, ctx.out().body());
    atom.uid(ctx.out().disjunctive_rule(atom.uid()));
    // Note: in principle, it would be possible to detect false disjunctions
    // in the stratified case.
    return true;
}

void StmDisjunction::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    // enqueue the element statements for propagation
    if (state_->index() != stratified_index && state_->base().has_update()) {
        queue.propagate(state_->index());
    }
}

auto StmDisjunction::do_priority() const -> size_t {
    return priority_;
}

void StmDisjunction::do_print_head(std::ostream &out) const {
    state_->print(out, false);
}

void StmDisjunction::do_print(std::ostream &out) const {
    out << priority_ << ": ";
    state_->print(out, true);
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of StmDisjunctionElem

auto StmDisjunctionElem::do_body() const -> ULitVec const & {
    return body_;
}

auto StmDisjunctionElem::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    head_->vars(res);
    return res;
}

void StmDisjunctionElem::do_init(size_t gen) {
    base_->update(gen);
}

auto StmDisjunctionElem::do_report(EvalContext const &ctx) -> bool {
    // NOTE: the body matched the disjunction atom, so it is not looked up again
    assert(lit_->offset() != invalid_offset);
    if (auto it = state_->base().nth(lit_->offset()); !it.value().is_fact()) {
        state_->insert_elem(ctx, it, *this);
    }
    return true;
}

void StmDisjunctionElem::do_propagate([[maybe_unused]] SymbolStore &store, OutputStm &out, Queue &queue) {
    // This is called after all statements on the current priority have been
    // processed. Thus, all element statements have been processed. Here, the
    // heads derived by the disjunction are propagated.
    state_->propagate(out, queue);
}

auto StmDisjunctionElem::do_priority() const -> size_t {
    return std::numeric_limits<size_t>::max();
}

void StmDisjunctionElem::do_print_head(std::ostream &out) const {
    auto p_var = [](std::ostream &out, auto const &x) { out << "X_" << x; };
    out << "#elem(g(" << Util::p_range(state_->global(), p_var) << ")," << *head_ << ")";
}

void StmDisjunctionElem::do_print(std::ostream &out) const {
    out << "max: ";
    print_head(out);
    if (auto indices = state_->indices(); !indices.empty()) {
        out << "[" << Util::p_range(indices, ",") << "]";
    }
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of LitDisjunction

void LitDisjunction::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::depend) {
        vars.insert(state().global().begin(), state().global().end());
    }
}

auto LitDisjunction::do_domain() const -> bool {
    // this is an auxiliary literal for binding variables
    return true;
}

auto LitDisjunction::do_single_pass() const -> bool {
    return state().single_pass_body();
}

auto LitDisjunction::do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                std::vector<bool> const &bound) -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    auto &match = static_cast<MatchAggr<StateDisjunction> &>(*this);
    auto index = std::optional<size_t>{};
    if (state().index() != stratified_index && type == MatcherType::new_atoms) {
        index = state().index();
    }
    return {make_atom_matcher(mbr, bound, state().base(), match, type, offset_), index};
}

auto LitDisjunction::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // Note: the literal binds the global variables and the disjunction atoms
    // are the domain of the element, so it is matched first.
    return 0;
}

auto LitDisjunction::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitDisjunction::do_print(std::ostream &out) const {
    state().print(out, true);
}

auto LitDisjunction::do_output([[maybe_unused]] EvalContext const &ctx, [[maybe_unused]] OutputLit &out) const -> bool {
    return false;
}

auto LitDisjunction::do_copy() const -> ULit {
    // NOTE: element statements reference their literal to get the matched
    // atom, so copies must not end up in their bodies
    return std::make_unique<LitDisjunction>(state());
}

auto LitDisjunction::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(&state()));
}

auto LitDisjunction::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitDisjunction const *>(&other);
    return x != nullptr && &state() == &x->state();
}

} // namespace CppClingo::Ground
