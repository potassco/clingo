#include <clingo/ground/condlit.hh>
#include <clingo/ground/matcher.hh>

#include <clingo/core/logger.hh>

#include <clingo/util/print.hh>

#include <algorithm>
#include <cmath>

namespace CppClingo::Ground {

namespace {

void print_vars(std::ostream &out, VariableVec const &vars) {
    for (auto var : vars) {
        out << ",X_" << var;
    }
}

//! Output a conditional literal without duplicate elements.
//!
//! Elements can repeat if local variables only occur in literals that are
//! facts. Equal conditions and conclusions have equal ids.
void output_cond_lit(OutputStm &out, size_t uid, std::vector<OutputStm::CondLit> &elems) {
    std::ranges::sort(elems);
    auto [it, end] = std::ranges::unique(elems);
    elems.erase(it, end);
    out.cond_lit(uid, elems);
}

} // namespace

// AtomCondLit

void AtomCondLit::add_elem(size_t index, bool blocked, bool is_false) {
    assert(!is_false || blocked);
    assert(false_ == 0);
    if (blocked) {
        ++blocked_;
    }
    // NOTE: the false element alone makes the output of the atom false, so
    // the other elements are dropped and no further ones are added; an atom
    // that has already been propagated stays propagated (grounding is
    // monotonic), only its output becomes false
    if (is_false) {
        false_ = 1;
        elems_.clear();
    }
    elems_.emplace_back(index);
}

auto AtomCondLit::unblock() -> bool {
    assert(blocked_ > 0);
    --blocked_;
    return enqueue();
}

auto AtomCondLit::enqueue() -> bool {
    // NOTE: false elements are blocked and never unblocked, so false atoms
    // always have blocked elements
    assert(false_ == 0 || blocked_ > 0);
    if (enqueued_ == 0 && !is_propagated() && blocked_ == 0) {
        enqueued_ = 1;
        return true;
    }
    return false;
}

auto AtomCondLit::propagate() -> bool {
    assert(!is_propagated() && enqueued_ != 0);
    enqueued_ = 0;
    assert(false_ == 0 || blocked_ > 0);
    return blocked_ == 0;
}

[[nodiscard]] auto AtomCondLit::is_fact(MapElemCondLit const &elems) const -> bool {
    return std::ranges::all_of(elems_, [&elems](auto idx) { return elems.nth(idx).value().is_fact(); });
}

// StateCondLit

void StateCondLit::vars(VariableSet &res, bool all) const {
    if (all) {
        res.insert(local_.begin(), local_.end());
    }
    res.insert(global_.begin(), global_.end());
}

auto StateCondLit::vars(bool all) const -> VariableSet {
    VariableSet res;
    res.reserve(all ? global_.size() + local_.size() : global_.size());
    vars(res, all);
    return res;
}

auto StateCondLit::global() const -> VariableVec const & {
    return global_;
}

auto StateCondLit::local() const -> VariableVec const & {
    return local_;
}

auto StateCondLit::index() const -> size_t {
    return index_;
}

void StateCondLit::add_empty(Assignment const &ass) {
    if (syms_atom_ == nullptr) {
        syms_atom_ = static_cast<Symbol *>(mbr_.allocate(global_.size() * sizeof(Symbol), alignof(Symbol)));
    }
    std::ranges::transform(global_, syms_atom_, [&ass](auto const &var) { return *ass[var]; });
    auto [it, ins] = atoms_.try_emplace(syms_atom_);
    if (ins) {
        syms_atom_ = nullptr;
        if (it.value().enqueue()) {
            propagate_.emplace_back(std::distance(atoms_.begin(), it));
        }
    }
}

void StateCondLit::add_premise(EvalContext const &ctx, ULitVec const &premise) {
    // no further elements have to be accumulated if the literal is false
    auto it = atom_find(ctx.ass());
    if (it.value().is_false()) {
        return;
    }

    auto fact = output_lits(ctx, premise, ctx.out().cond());

    auto &ass = ctx.ass();
    auto *syms_elem = static_cast<Symbol *>(mbr_.allocate((local_.size() + 1) * sizeof(Symbol), alignof(Symbol)));
    auto *kt = syms_elem;
    *kt = Symbol::from_rep(std::distance(atoms_.begin(), it));
    for (auto var : local_) {
        kt = std::next(kt);
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        *kt = *ass[var];
    }

    auto [jt, ins] = elems_.try_emplace(syms_elem, ctx.out().cond_id(), fact);
    // an element can only be added once
    assert(ins);

    // NOTE: without a conclusion, a blocked element can never be unblocked
    auto blocked = jt.value().is_blocked();
    it.value().add_elem(std::distance(elems_.begin(), jt), blocked, blocked && !has_conclusion_);
    // NOTE: all elements become part of the premise base, which is a view on
    // the elements; in principle, only elements whose premise is a fact have
    // to be grounded further, but the conclusions of the others are needed
    // for the output
    // NOTE: the atom does not have to be enqueued here because adding an
    // element never unblocks it
}

void StateCondLit::add_conclusion(Assignment const &ass, MapAtomCondLit::iterator it, size_t conclusion, bool fact) {
    assert(it != atoms_.end());
    auto jt = elem_find(ass, it);
    assert(jt != elems_.end());
    auto &elem = jt.value();
    auto blocked = elem.is_blocked();
    elem.set_conclusion(conclusion, fact);
    if (blocked && it.value().unblock()) {
        propagate_.emplace_back(atom_index(it));
    }
}

auto StateCondLit::propagate() -> bool {
    bool res = false;
    for (auto atom_index : propagate_) {
        auto it = atoms_.nth(atom_index);
        if (it.value().propagate()) {
            base_lit_.add(it);
            res = true;
        }
    }
    propagate_.clear();
    return res;
}

auto StateCondLit::domain() const -> bool {
    return domain_;
}

auto StateCondLit::has_conclusion() const -> bool {
    return has_conclusion_;
}

auto StateCondLit::base_empty() -> BaseCondLitEmpty & {
    return base_empty_;
}

auto StateCondLit::base_premise() -> BaseCondLitPremise & {
    return base_premise_;
}

auto StateCondLit::base_lit() -> BaseCondLit & {
    return base_lit_;
}

auto StateCondLit::atom_is_fact(MapAtomCondLit::iterator it) -> bool {
    if (!sp_premise_) {
        return false;
    }
    assert(it != atoms_.end());
    return it->second.is_fact(elems_);
}

auto StateCondLit::atom_index(Assignment const &ass) -> std::optional<size_t> {
    if (auto it = atom_find(ass); it != atoms_.end()) {
        return atom_index(it);
    }
    return std::nullopt;
}

auto StateCondLit::atom_nth(size_t index) -> MapAtomCondLit::iterator {
    return atoms_.nth(index);
}

auto StateCondLit::atom_index(MapAtomCondLit::const_iterator it) const -> size_t {
    return std::distance(atoms_.begin(), it);
}

auto StateCondLit::atom_find(Assignment const &ass) -> MapAtomCondLit::iterator {
    temp_syms_.clear();
    for (auto var : global_) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        temp_syms_.emplace_back(ass[var].value());
    }
    return atoms_.find(temp_syms_.data());
}

auto StateCondLit::elem_find(Assignment const &ass, MapAtomCondLit::iterator it) -> MapElemCondLit::iterator {
    temp_syms_.clear();
    temp_syms_.emplace_back(Symbol::from_rep(atom_index(it)));
    for (auto var : local_) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        temp_syms_.emplace_back(ass[var].value());
    }
    return elems_.find(temp_syms_.data());
}

void StateCondLit::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    std::vector<OutputStm::CondLit> elems;
    for (auto const &[tuple, atom] : atoms_) {
        if (auto uid = atom.uid(); uid) {
            elems.clear();
            for (auto const &elem_idx : atom.elems()) {
                auto const &elem = elems_.nth(elem_idx)->second;
                // NOTE: an element whose premise is a fact and whose
                // conclusion has not been derived is false and makes the
                // whole conditional literal false
                if (elem.is_blocked()) {
                    elems.clear();
                    elems.emplace_back(elem.conclusion(), elem.premise());
                    break;
                }
                if (!elem.is_fact()) {
                    elems.emplace_back(elem.conclusion(), elem.premise());
                }
            }
            output_cond_lit(out, *uid, elems);
        }
    }
}

// StateCondLitStrat

auto StateCondLitStrat::global() const -> VariableVec const & {
    return global_;
}

auto StateCondLitStrat::local() const -> VariableVec const & {
    return local_;
}

auto StateCondLitStrat::domain() const -> bool {
    return domain_;
}

auto StateCondLitStrat::add(Assignment const &ass) -> bool {
    if (syms_atom_ == nullptr) {
        syms_atom_ = static_cast<Symbol *>(mbr_.allocate(global_.size() * sizeof(Symbol), alignof(Symbol)));
    }
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    std::ranges::transform(global_, syms_atom_, [&ass](auto const &var) { return *ass[var]; });
    auto [it, ins] = atoms_.try_emplace(syms_atom_);
    if (ins) {
        syms_atom_ = nullptr;
    }
    current_ = std::distance(atoms_.begin(), it);
    return ins;
}

auto StateCondLitStrat::current() const -> size_t {
    return current_;
}

auto StateCondLitStrat::atom(size_t index) const -> AtomCondLitStrat const & {
    return atoms_.nth(index)->second;
}

auto StateCondLitStrat::add_premise(EvalContext const &ctx, std::span<ULit const> premise) -> bool {
    auto &atom = atoms_.nth(current_).value();
    assert(!atom.is_false());
    // NOTE: the premises of domain literals are facts
    if (domain_ || output_lits(ctx, premise, ctx.out().cond())) {
        atom.set_false();
        return false;
    }
    atom.add_elem(ctx.out().cond_id());
    return true;
}

auto StateCondLitStrat::output_lit(EvalContext const &ctx, size_t index, OutputLit &out) -> bool {
    auto &atom = atoms_.nth(index).value();
    if (auto uid = atom.uid(); uid) {
        std::ignore = out.delayed(Sign::none, uid);
        return true;
    }
    if (atom.is_fact()) {
        return false;
    }
    auto uid = out.delayed(Sign::none, std::nullopt);
    elems_.clear();
    for (auto premise : atom.premises()) {
        elems_.emplace_back(std::nullopt, premise);
    }
    output_cond_lit(ctx.out(), uid, elems_);
    atom.define(uid);
    return true;
}

void StateCondLitStrat::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store,
                               [[maybe_unused]] OutputStm &out) {
}

// MatchCondLit

auto MatchCondLit::vars() const -> VariableSet {
    return state_->vars(type_ == LitCondLitType::premise);
}

auto MatchCondLit::signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind) -> VariableVec {
    return {bound.begin(), bound.end()};
}

auto MatchCondLit::match(EvalContext const &ctx, Symbol const *sym) const -> bool {
    if (type_ == LitCondLitType::premise) {
        auto it = state_->atom_nth(Symbol::to_rep(*sym));
        match_(ctx.ass(), it.key(), state_->global());
        match_(ctx.ass(), std::next(sym), state_->local());
    } else {
        match_(ctx.ass(), sym, state_->global());
    }
    return true;
}

auto MatchCondLit::eval(EvalContext const &ctx) const -> std::optional<Symbol const *> {
    eval_.clear();
    bool is_premise = type_ == LitCondLitType::premise;
    if (is_premise) {
        if (auto index = state_->atom_index(ctx.ass()); index) {
            eval_.emplace_back(Symbol::from_rep(*index));
        } else {
            return std::nullopt;
        }
    }
    for (auto var : is_premise ? state_->local() : state_->global()) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        eval_.emplace_back(ctx.ass()[var].value());
    }
    return eval_.data();
}

auto operator<<(std::ostream &out, MatchCondLit const &m) -> std::ostream & {
    out << "#cond_lit(" << m.type_;
    print_vars(out, m.state_->global());
    if (m.type_ == LitCondLitType::premise) {
        print_vars(out, m.state_->local());
    }
    out << ")";
    return out;
}

auto MatchCondLit::state() const -> StateCondLit & {
    return *state_;
}

auto MatchCondLit::type() const -> LitCondLitType {
    return type_;
}

void MatchCondLit::match_(Assignment &ass, Symbol const *sym, VariableVec const &vars) {
    // NOTE: the matchers unbind all variables of the literal before matching
    // and global and local variables are disjoint
    for (auto var : vars) {
        assert(!ass[var].has_value());
        ass[var] = *sym;
        sym = std::next(sym);
    }
}

// LitCondLit

auto operator<<(std::ostream &out, LitCondLitType type) -> std::ostream & {
    switch (type) {
        case LitCondLitType::empty: {
            out << "empty";
            break;
        }
        case LitCondLitType::premise: {
            out << "premise";
            break;
        }
        case LitCondLitType::lit: {
            out << "lit";
            break;
        }
    }
    return out;
}

void LitCondLit::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::depend) {
        state().vars(vars, type() == LitCondLitType::premise);
    }
}

auto LitCondLit::do_domain() const -> bool {
    return type() != LitCondLitType::lit || state().domain();
}

auto LitCondLit::do_single_pass() const -> bool {
    return index_ == stratified_index;
}

auto LitCondLit::do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type, std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    auto index = std::optional<size_t>{};
    if (index_ != stratified_index && type == MatcherType::new_atoms) {
        index = index_;
    }
    auto &match = static_cast<MatchCondLit &>(*this);
    offset_ = invalid_offset;
    if (this->type() == LitCondLitType::empty) {
        return {make_atom_matcher(mbr, bound, state().base_empty(), match, type, offset_), index};
    }
    if (this->type() == LitCondLitType::premise) {
        return {make_atom_matcher(mbr, bound, state().base_premise(), match, type, offset_), index};
    }
    return {make_atom_matcher(mbr, bound, state().base_lit(), match, type, offset_), index};
}

auto LitCondLit::do_score(std::vector<bool> const &bound, double estimate) const -> double {
    // NOTE: the literal is scored like an atom whose arguments are its
    // variables (see TermTuple::do_score); its base is usually still empty at
    // linearization time, so the estimate is used for its size
    auto &state = this->state();
    auto size = 0.0;
    switch (type()) {
        case LitCondLitType::empty: {
            size = static_cast<double>(state.base_empty().size());
            break;
        }
        case LitCondLitType::premise: {
            size = static_cast<double>(state.base_premise().size());
            break;
        }
        case LitCondLitType::lit: {
            size = static_cast<double>(state.base_lit().size());
            break;
        }
    }
    if (!single_pass()) {
        size = std::max(size, estimate);
    }
    auto const &global = state.global();
    auto const &local = state.local();
    auto num = global.size() + (type() == LitCondLitType::premise ? local.size() : 0);
    if (num == 0) {
        return 0;
    }
    auto len = static_cast<double>(num);
    auto root = std::max(1.0, std::pow(size, 1.0 / len));
    auto unbound = [&bound](auto var) { return !bound[var]; };
    auto score = static_cast<double>(std::ranges::count_if(global, unbound));
    if (type() == LitCondLitType::premise) {
        score += static_cast<double>(std::ranges::count_if(local, unbound));
    }
    return score * root / len;
}

auto LitCondLit::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitCondLit::do_print(std::ostream &out) const {
    out << static_cast<MatchCondLit const &>(*this);
    if (index_ != stratified_index) {
        out << "[" << index_ << "]";
    }
}

auto LitCondLit::do_output([[maybe_unused]] EvalContext const &ctx, OutputLit &out) const -> bool {
    if (type() == LitCondLitType::lit) {
        // NOTE: the literal has been matched and the matcher stores the
        // index of the atom in the base
        assert(offset_ != invalid_offset);
        auto it = state().base_lit().nth(offset_);
        if (state().atom_is_fact(it)) {
            return false;
        }
        it.value().uid(out.delayed(Sign::none, it.value().uid()));
        return true;
    }
    return false;
}

auto LitCondLit::do_copy() const -> ULit {
    return std::make_unique<LitCondLit>(type(), state(), index_);
}

auto LitCondLit::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash_combine(type(), reinterpret_cast<uintptr_t>(&state()));
}

auto LitCondLit::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitCondLit const *>(&other);
    return x != nullptr && std::make_tuple(type(), &state()) == std::make_tuple(x->type(), &x->state());
}

// LitCondLitStrat

namespace {

class MatcherCondLitStrat : public OnceMatcher {
  public:
    MatcherCondLitStrat(StateCondLitStrat &state, Instantiator inst, size_t &offset)
        : state_{&state}, inst_{std::move(inst)}, offset_{&offset} {}

  private:
    void do_init(InstantiationContext const &ctx, size_t gen) override { inst_.init(ctx, gen); }
    auto do_once(EvalContext const &ctx) -> bool override {
        if (state_->add(ctx.ass())) {
            CLINGO_REPORT(ctx.log(), trace) << "<<< begin nested instantiation";
            inst_.bind(ctx.ass(), state_->global());
            std::ignore = inst_.instantiate(ctx.log(), ctx.store(), ctx.out(), nullptr);
            CLINGO_REPORT(ctx.log(), trace) << ">>> end nested instantiation";
        }
        *offset_ = state_->current();
        return !state_->atom(*offset_).is_false();
    }
    void do_print(std::ostream &out) const override {
        out << "#cond_lit(lit";
        print_vars(out, state_->global());
        out << ")";
    }

    StateCondLitStrat *state_;
    Instantiator inst_;
    size_t *offset_;
};

} // namespace

auto LitCondLitStrat::do_report(EvalContext const &ctx) -> bool {
    // NOTE: instantiation stops once the literal is false
    return state_->add_premise(ctx, premise_);
}

auto LitCondLitStrat::do_priority() const -> size_t {
    return 0;
}

void LitCondLitStrat::do_print_head(std::ostream &out) const {
    out << "#cond_lit(premise";
    print_vars(out, state_->global());
    print_vars(out, state_->local());
    out << ")";
}

void LitCondLitStrat::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::provide) {
        vars.insert(state_->global().begin(), state_->global().end());
    }
}

auto LitCondLitStrat::do_domain() const -> bool {
    return state_->domain();
}

auto LitCondLitStrat::do_single_pass() const -> bool {
    return true;
}

auto LitCondLitStrat::do_matcher(std::pmr::monotonic_buffer_resource &mbr, [[maybe_unused]] MatcherType type,
                                 [[maybe_unused]] std::vector<bool> const &bound)
    -> std::pair<UMatcher, std::optional<size_t>> {
    offset_ = invalid_offset;
    auto lin = Linearizer{mbr, EstimateFunction::average, EstimateSelector::pred, AssignmentHeuristic{}};
    auto queue = Queue{};
    lin.start(queue);
    // NOTE: the elements are not identified by the local variables, so
    // instances differing only in local variables of domain literals are
    // duplicates; the linearizer adds the variables of the other literals,
    // whose output depends on them, and the global variables are outer ones
    lin.prepare(static_cast<InstanceCallback &>(*this), premise_, {}, state_->global());
    auto insts = queue.release();
    assert(insts.size() == 1);
    return {std::make_unique<MatcherCondLitStrat>(*state_, std::move(insts.front()), offset_), std::nullopt};
}

auto LitCondLitStrat::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    // NOTE: the nested instantiation is expensive, so the literal is placed
    // after all literals binding variables
    return std::numeric_limits<double>::max();
}

auto LitCondLitStrat::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitCondLitStrat::do_print(std::ostream &out) const {
    out << "#cond_lit(lit";
    print_vars(out, state_->global());
    out << ")";
}

auto LitCondLitStrat::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    assert(offset_ != invalid_offset);
    return state_->output_lit(ctx, offset_, out);
}

auto LitCondLitStrat::do_copy() const -> ULit {
    ULitVec premise;
    premise.reserve(premise_.size());
    for (auto const &lit : premise_) {
        premise.emplace_back(lit->copy());
    }
    return std::make_unique<LitCondLitStrat>(*state_, std::move(premise), node_);
}

auto LitCondLitStrat::do_hash() const -> size_t {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return Util::value_hash(reinterpret_cast<uintptr_t>(state_));
}

auto LitCondLitStrat::do_equal_to(Lit const &other) const -> bool {
    auto const *x = dynamic_cast<LitCondLitStrat const *>(&other);
    return x != nullptr && state_ == x->state_;
}

// StmCondLit

auto operator<<(std::ostream &out, StmCondLitType type) -> std::ostream & {
    switch (type) {
        case StmCondLitType::empty: {
            out << "empty";
            break;
        }
        case StmCondLitType::premise: {
            out << "premise";
            break;
        }
        case StmCondLitType::conclusion: {
            out << "conclusion";
            break;
        }
    }
    return out;
}

void StmCondLit::do_print_head(std::ostream &out) const {
    out << "#cond_lit(" << type_;
    print_vars(out, state_->global());
    if (type_ != StmCondLitType::empty) {
        print_vars(out, state_->local());
    }
    out << ")";
}
void StmCondLit::do_print(std::ostream &out) const {
    out << prio_ << ": ";
    print_head(out);
    if (index_ != stratified_index) {
        out << "[" << index_ << "]";
    }
    out << " <- " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

auto StmCondLit::do_body() const -> ULitVec const & {
    return body_;
}

auto StmCondLit::do_important() const -> VariableSet {
    return state_->vars(type_ != StmCondLitType::empty);
}

void StmCondLit::do_init(size_t gen) {
    switch (type_) {
        case StmCondLitType::empty: {
            state_->base_empty().ensure(gen);
            break;
        }
        case StmCondLitType::premise: {
            // NOTE: the premise statement also adds conditional literals that
            // can be propagated right away (see do_propagate)
            state_->base_premise().ensure(gen);
            state_->base_lit().ensure(gen);
            break;
        }
        case StmCondLitType::conclusion: {
            state_->base_lit().ensure(gen);
            break;
        }
    }
}

auto StmCondLit::do_report(EvalContext const &ctx) -> bool {
    switch (type_) {
        case StmCondLitType::empty: {
            state_->add_empty(ctx.ass());
            break;
        }
        case StmCondLitType::premise: {
            state_->add_premise(ctx, body_);
            break;
        }
        case StmCondLitType::conclusion: {
            auto it = state_->atom_find(ctx.ass());
            // NOTE: only atoms without a conclusion can become false
            assert(!it.value().is_false());
            // By construction, the literal at the end of the body is the
            // conclusion. Using a condition here is the easiest way to obtain
            // an id for the conclusion. It would also be possible to implement
            // something to get an id for a single literal. However, it is also
            // possible to optimize small size conditions, which should provide
            // similar storage benefits and keeps the interface simpler.
            auto fact = output_lits(ctx, body_, ctx.out().cond());
            state_->add_conclusion(ctx.ass(), it, ctx.out().cond_id(), fact);
            break;
        }
    }
    return true;
}

void StmCondLit::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    switch (type_) {
        case StmCondLitType::empty: {
            if (state_->base_empty().has_update() && (index_ != stratified_index)) {
                queue.propagate(index_);
            }

            break;
        }
        case StmCondLitType::premise: {
            // NOTE: only the conclusion statement consumes the premise base
            if (state_->has_conclusion() && state_->base_premise().has_update() && (index_ != stratified_index)) {
                queue.propagate(index_);
            }

            // conditional literals without blocked elements can be propagated right away
            if (state_->propagate()) {
                queue.propagate(state_->index());
            }
            break;
        }
        case StmCondLitType::conclusion: {
            // NOTE: the base of conditional literals only grows in
            // StateCondLit::propagate, which signals its own updates
            if (state_->propagate()) {
                queue.propagate(state_->index());
            }
            break;
        }
    }
}

auto StmCondLit::do_priority() const -> size_t {
    return prio_;
}

void StateCondLit::mark(SymbolCollector &gc) const {
    for (auto const &[key, atom] : atoms_) {
        mark_symbols(gc, {key, global_.size()});
    }
    // NOTE: the keys of elements start with the index of their atom
    for (auto const &[key, elem] : elems_) {
        mark_symbols(gc, {std::next(key), local_.size()});
    }
    base_empty_.mark_context(gc);
    base_premise_.mark_context(gc);
    base_lit_.mark_context(gc);
}

void StateCondLitStrat::mark(SymbolCollector &gc) const {
    // NOTE: the elements of the current literal are only used during a
    // nested instantiation, which does not yield to garbage collection
    for (auto const &[key, atom] : atoms_) {
        mark_symbols(gc, {key, global_.size()});
    }
}

} // namespace CppClingo::Ground
