#include <clingo/ground/theory_atom.hh>

#include <limits>

namespace CppClingo::Ground {

// definition of AtomTheory

void AtomTheory::add_elem(size_t idx) {
    elems_.emplace_back(idx);
}

auto AtomTheory::elems() const -> std::span<size_t const> {
    return elems_;
}

auto AtomTheory::uid() const -> std::optional<size_t> {
    return uid_ != invalid_offset ? std::make_optional(uid_) : std::nullopt;
}

void AtomTheory::uid(size_t uid) {
    assert(uid_ == invalid_offset || uid_ == uid);
    uid_ = uid;
}

// definition of StateTheory

void StateTheory::print(std::ostream &out, [[maybe_unused]] bool print_index) const {
    out << "&" << *name_ << "(" << Util::p_range(global_, [](std::ostream &out, auto var) { out << "X_" << var; })
        << ")";
    if (guard_) {
        out << " " << *guard_->first << " " << *guard_->second;
    }
}

auto StateTheory::global() const -> VariableVec const & {
    return global_;
}

auto StateTheory::name() const -> UTerm const & {
    return name_;
}

auto StateTheory::guard() const -> TheoryRGuard const & {
    return guard_;
}

auto StateTheory::base() -> BaseTheory & {
    return base_;
}

void StateTheory::elems(UStmVec elems) {
    elems_ = std::move(elems);
}

auto StateTheory::insert_atom(EvalContext const &ctx, Symbol name, std::optional<size_t> rhs) -> AtomMap::iterator {
    [[maybe_unused]] auto res = AtomKeyAggr::construct(mbr_, ctx, global_, {}, atom_key_);
    assert(res);
    auto [it, ins] = base_.add(atom_key_->syms(), name, rhs);
    if (ins) {
        atom_key_ = nullptr;
    }
    return it;
}

void StateTheory::insert_elem(EvalContext const &ctx, size_t atom_idx, UTheoryTermVec const &tuple,
                              ElementKey *&elem_key, std::span<ULit const> cond) {
    ElementKey::construct(mbr_, atom_idx, tuple.size(), elem_key, [&](std::span<size_t> vals) {
        std::ranges::transform(tuple, vals.begin(),
                               [&](auto const &term) { return term->output(ctx, ctx.out().theory()); });
        return true;
    });
    auto [jt, jns] = tuples_.try_emplace(elem_key);
    if (jns) {
        elem_key = nullptr;
        base_.nth(atom_idx).value().add_elem(jt - tuples_.begin());
    }
    add_cond(jt.value(), output_cond(ctx, cond).first);
}

void StateTheory::output(Logger &log, SymbolStore &store, OutputStm &out) {
    CLINGO_REPORT(log, debug) << "    delayed statements";
    for (auto const &stm : elems_) {
        CLINGO_REPORT(log, debug) << "      " << *stm;
    }
    auto ass = Assignment{};
    auto lin = Linearizer{*lin_mbr_, EstimateFunction::average, EstimateSelector::pred, AssignmentHeuristic{}};
    auto queue = Queue{};
    lin.start(queue);
    for (auto &elem : elems_) {
        lin.prepare(*elem, elem->body(), elem->important());
    }
    std::ignore = queue.process(log, store, out);
    auto &thy = out.theory();
    // NOTE: the elements of an atom are distinct: tuples are unique per atom
    // and the condition ids of a tuple are sorted and unique
    auto elems = std::vector<size_t>{};
    auto guard = OutputTheory::OptGuard{};
    if (guard_) {
        guard.emplace(*guard_->first, size_t{});
    }
    for (auto const &atm : base_.atoms()) {
        elems.clear();
        for (auto const &elem : atm.second.elems()) {
            auto const &[tuple, conds] = *tuples_.nth(elem);
            for (auto const &cond : conds) {
                elems.emplace_back(thy.elem(tuple->span(), cond));
            }
        }
        if (guard_) {
            // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
            guard->second = *atm.second.rhs();
        }
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        thy.atom(type_, *atm.second.uid(), atm.second.name(), elems, guard);
    }
}

// definition of MatchTheory

// definition of StmTheoryElement

auto StmTheoryElement::do_body() const -> ULitVec const & {
    return body_;
}

auto StmTheoryElement::do_important() const -> VariableSet {
    auto res = VariableSet{};
    res.insert(state_->global().begin(), state_->global().end());
    for (auto const &term : tuple_) {
        term->vars(res);
    }
    return res;
}

void StmTheoryElement::do_init(size_t gen) {
    state_->base().update(gen);
}

auto StmTheoryElement::do_report(EvalContext const &ctx) -> bool {
    assert(lit_->offset() != invalid_offset);
    state_->insert_elem(ctx, lit_->offset(), tuple_, elem_key_, body_);
    return true;
}

auto StmTheoryElement::do_priority() const -> size_t {
    return std::numeric_limits<size_t>::max();
}

void StmTheoryElement::do_print_head(std::ostream &out) const {
    auto p_var = [](std::ostream &out, auto const &x) { out << "X_" << x; };
    auto p_term = [](std::ostream &out, auto const &x) { out << *x; };
    out << "#elem(g(" << Util::p_range(state_->global(), p_var) << "),t(" << Util::p_range(tuple_, p_term) << "))";
}

void StmTheoryElement::do_print(std::ostream &out) const {
    out << "max: ";
    print_head(out);
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

// definition of LitBdTheory

void LitBdTheory::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::provide) {
        vars.insert(state_->global().begin(), state_->global().end());
    }
}

auto LitBdTheory::do_domain() const -> bool {
    return false;
}

auto LitBdTheory::do_single_pass() const -> bool {
    return true;
}

auto LitBdTheory::do_matcher([[maybe_unused]] std::pmr::monotonic_buffer_resource &mbr,
                             [[maybe_unused]] MatcherType type, [[maybe_unused]] std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    return {make_once_matcher(*state_->name(), name_), std::nullopt};
}

auto LitBdTheory::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    return 0;
}

auto LitBdTheory::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitBdTheory::do_print(std::ostream &out) const {
    out << sign_;
    state_->print(out, true);
}

auto LitBdTheory::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    auto rhs = std::optional<size_t>{};
    if (auto const &guard = state_->guard()) {
        rhs.emplace(guard->second->output(ctx, ctx.out().theory()));
    }
    auto &atm = state_->insert_atom(ctx, name_, rhs).value();
    atm.uid(out.delayed(sign_, atm.uid()));
    return true;
}

auto LitBdTheory::do_copy() const -> ULit {
    return std::make_unique<LitBdTheory>(*state_, sign_);
}

auto LitBdTheory::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(state_));
}

auto LitBdTheory::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitBdTheory const *>(&other);
    return x != nullptr && state_ == x->state_ && sign_ == x->sign_;
}

// definition of StmHdTheory

auto StmHdTheory::do_body() const -> ULitVec const & {
    return body_;
}

auto StmHdTheory::do_important() const -> VariableSet {
    return VariableSet{state_->global().begin(), state_->global().end()};
}

void StmHdTheory::do_init([[maybe_unused]] size_t gen) {
    state_->base().update(gen);
}

auto StmHdTheory::do_report(EvalContext const &ctx) -> bool {
    if (auto name = state_->name()->eval(ctx)) {
        output_lits(ctx, body_, ctx.out().body());
        auto rhs = std::optional<size_t>{};
        if (auto const &guard = state_->guard()) {
            rhs.emplace(guard->second->output(ctx, ctx.out().theory()));
        }
        auto &atm = state_->insert_atom(ctx, *name, rhs).value();
        atm.uid(ctx.out().theory_rule(atm.uid()));
    }
    return true;
}

auto StmHdTheory::do_priority() const -> size_t {
    return std::numeric_limits<size_t>::max();
}

void StmHdTheory::do_print_head(std::ostream &out) const {
    state_->print(out, true);
}

void StmHdTheory::do_print(std::ostream &out) const {
    out << "max: ";
    print_head(out);
    out << " :- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

void StateTheory::mark(SymbolCollector &gc) const {
    // NOTE: elements are identified by the ids of their theory terms
    for (auto const &[key, atom] : base_.atoms()) {
        mark_symbols(gc, {key, global_.size()});
        gc.mark(atom.name());
    }
    base_.mark_context(gc);
}

} // namespace CppClingo::Ground
