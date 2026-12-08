#include <clingo/ground/condlit.hh>
#include <clingo/ground/matcher.hh>

#include <clingo/core/logger.hh>

#include <clingo/util/print.hh>

namespace CppClingo::Ground {

namespace {

void print_vars(std::ostream &out, VariableVec const &vars) {
    for (auto var : vars) {
        out << ",X_" << var;
    }
}

} // namespace

// StateAtomCondLit

void StateAtomCondLit::add_elem(size_t index, StateCondLitElem const &elem) {
    elems_.emplace_back(index);
    if (elem.is_blocked()) {
        ++blocked_;
    }
    // NOTE: grounding is monotonic, so an atom that has already been
    // propagated must not be marked false; the false element still makes its
    // output false
    if (elem.is_false() && propagated_ == 0) {
        false_ = 1;
    }
}

auto StateAtomCondLit::unblock() -> bool {
    assert(blocked_ > 0);
    --blocked_;
    return enqueue();
}

auto StateAtomCondLit::enqueue() -> bool {
    // NOTE: false elements are blocked and never unblocked, so false atoms
    // always have blocked elements
    assert(false_ == 0 || blocked_ > 0);
    if (enqueued_ == 0 && propagated_ == 0 && blocked_ == 0) {
        enqueued_ = 1;
        return true;
    }
    return false;
}

auto StateAtomCondLit::propagate() -> bool {
    assert(propagated_ == 0 && enqueued_ != 0);
    enqueued_ = 0;
    assert(false_ == 0 || blocked_ > 0);
    if (blocked_ == 0) {
        propagated_ = 1;
    }
    return propagated_ != 0;
}

[[nodiscard]] auto StateAtomCondLit::is_fact(MapElemCondLit const &elems) const -> bool {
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

auto StateCondLit::vars_global() const -> VariableVec const & {
    return global_;
}

auto StateCondLit::vars_local() const -> VariableVec const & {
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

    auto [jt, ins] = elems_.try_emplace(syms_elem, ctx.out().cond_id(), fact, has_conclusion_);
    // an element can only be added once
    assert(ins);

    it.value().add_elem(std::distance(elems_.begin(), jt), jt.value());
    // NOTE: in principle, only elements whose premise is a fact have to be
    // grounded further. All elements are added to the base anyway to gather
    // their conclusions for the output.
    if (has_conclusion_) {
        base_premise_.add(jt);
    }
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
    std::vector<std::pair<std::optional<size_t>, size_t>> elems;
    for (auto const &[tuple, atom] : atoms_) {
        if (auto uid = atom.uid(); uid) {
            elems.clear();
            for (auto const &elem_idx : atom.elems()) {
                auto const &[tuple, elem] = *elems_.nth(elem_idx);
                if (!elem.is_fact()) {
                    elems.emplace_back(elem.conclusion(), elem.premise());
                }
            }
            out.cond_lit(*uid, elems);
        }
    }
}

// StateCondLitStrat

void StateCondLitStrat::vars(VariableSet &res, bool all) const {
    if (all) {
        res.insert(local_.begin(), local_.end());
    }
    res.insert(global_.begin(), global_.end());
}

auto StateCondLitStrat::vars(bool all) const -> VariableSet {
    VariableSet res;
    res.reserve(all ? global_.size() + local_.size() : global_.size());
    vars(res, all);
    return res;
}

auto StateCondLitStrat::vars_global() const -> VariableVec const & {
    return global_;
}

auto StateCondLitStrat::vars_local() const -> VariableVec const & {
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

auto StateCondLitStrat::current() -> StateAtomCondLitStrat & {
    return atoms_.nth(current_).value();
}

void StateCondLitStrat::bind(Assignment &ass) const {
    auto const *sym = atoms_.nth(current_).key();
    for (auto var : global_) {
        ass[var] = *sym;
        sym = std::next(sym);
    }
}

auto StateCondLitStrat::find(Assignment const &ass) -> StateAtomCondLitStrat & {
    temp_syms_.clear();
    for (auto var : global_) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        temp_syms_.emplace_back(ass[var].value());
    }
    auto it = atoms_.find(temp_syms_.data());
    assert(it != atoms_.end());
    return it.value();
}

auto StateCondLitStrat::add_premise(EvalContext const &ctx, std::span<ULit const> premise) -> bool {
    auto &atom = current();
    assert(!atom.is_false());
    if (output_lits(ctx, premise, ctx.out().cond())) {
        atom.set_false();
        return false;
    }
    atom.add_elem(ctx.out().cond_id());
    return true;
}

void StateCondLitStrat::output([[maybe_unused]] Logger &log, [[maybe_unused]] SymbolStore &store, OutputStm &out) {
    std::vector<std::pair<std::optional<size_t>, size_t>> elems;
    for (auto const &[key, atom] : atoms_) {
        if (auto uid = atom.uid(); uid) {
            elems.clear();
            for (auto premise : atom.premises()) {
                elems.emplace_back(std::nullopt, premise);
            }
            out.cond_lit(*uid, elems);
        }
    }
}

// MatchCondLit

auto MatchCondLit::vars() const -> VariableSet {
    return state_->vars(type_ == LitCondLitType::premise);
}

auto MatchCondLit::signature(VariableSet const &bound, [[maybe_unused]] VariableSet const &bind) const -> VariableVec {
    static_cast<void>(this);
    return {bound.begin(), bound.end()};
}

auto MatchCondLit::match(EvalContext const &ctx, Symbol const *sym) const -> bool {
    if (type_ == LitCondLitType::premise) {
        auto it = state_->atom_nth(Symbol::to_rep(*sym));
        return match_(ctx.ass(), it.key(), state_->vars_global()) &&
               match_(ctx.ass(), std::next(sym), state_->vars_local());
    }
    return match_(ctx.ass(), sym, state_->vars_global());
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
    for (auto var : is_premise ? state_->vars_local() : state_->vars_global()) {
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        eval_.emplace_back(ctx.ass()[var].value());
    }
    return eval_.data();
}

auto operator<<(std::ostream &out, MatchCondLit const &m) -> std::ostream & {
    out << "#cond_lit(" << m.type_;
    print_vars(out, m.state_->vars_global());
    if (m.type_ == LitCondLitType::premise) {
        print_vars(out, m.state_->vars_local());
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

auto MatchCondLit::match_(Assignment &ass, Symbol const *sym, VariableVec const &vars) -> bool {
    for (auto var : vars) {
        if (auto &opt = ass[var]; opt) {
            if (*opt != *sym) {
                return false;
            }
        } else {
            ass[var] = *sym;
        }
        sym = std::next(sym);
    }
    return true;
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
            out << "condlit";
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
    if (this->type() == LitCondLitType::empty) {
        return {make_atom_matcher(mbr, bound, state().base_empty(), match, type, offset_), index};
    }
    if (this->type() == LitCondLitType::premise) {
        return {make_atom_matcher(mbr, bound, state().base_premise(), match, type, offset_), index};
    }
    return {make_atom_matcher(mbr, bound, state().base_lit(), match, type, offset_), index};
}

auto LitCondLit::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    return 1;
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

auto LitCondLit::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    if (type() == LitCondLitType::lit) {
        auto it = state().atom_find(ctx.ass());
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

//! Literal binding the global variables of a nested instantiation.
//!
//! The nested instantiator has its own assignment, so this literal binds the
//! global variables to the values of the current conditional literal. It must
//! come first because the remaining literals depend on these values.
class LitCondLitGlobal : public LitCheck {
  public:
    explicit LitCondLitGlobal(StateCondLitStrat &state) : state_{&state} {}

  private:
    auto do_check(EvalContext const &ctx) -> bool override {
        state_->bind(ctx.ass());
        return true;
    }
    void do_vars(VariableSet &vars, VarSelectMode mode) const override {
        if (mode != VarSelectMode::depend) {
            state_->vars(vars, false);
        }
    }
    [[nodiscard]] auto do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override {
        // NOTE: the literal must come first; no literal scores lower and the
        // literal comes first in the body, which breaks ties
        return -1;
    }
    void do_print(std::ostream &out) const override {
        out << "#cond_lit(global";
        print_vars(out, state_->vars_global());
        out << ")";
    }
    [[nodiscard]] auto do_copy() const -> ULit override { return std::make_unique<LitCondLitGlobal>(*state_); }

    StateCondLitStrat *state_;
};

class MatcherCondLitStrat : public OnceMatcher {
  public:
    MatcherCondLitStrat(StateCondLitStrat &state, Instantiator inst) : state_{&state}, inst_{std::move(inst)} {}

  private:
    void do_init(InstantiationContext const &ctx, size_t gen) override { inst_.init(ctx, gen); }
    auto do_once(EvalContext const &ctx) -> bool override {
        if (state_->add(ctx.ass())) {
            CLINGO_REPORT(ctx.log(), trace) << "<<< begin nested instantiation";
            std::ignore = inst_.instantiate(ctx.log(), ctx.store(), ctx.out(), nullptr);
            CLINGO_REPORT(ctx.log(), trace) << ">>> end nested instantiation";
        }
        return !state_->current().is_false();
    }
    void do_print(std::ostream &out) const override {
        out << "#cond_lit(lit";
        print_vars(out, state_->vars_global());
        out << ")";
    }

    StateCondLitStrat *state_;
    Instantiator inst_;
};

} // namespace

LitCondLitStrat::LitCondLitStrat(StateCondLitStrat &state, ULitVec premise, ProfileNodeInternal *node)
    : state_{&state}, node_{node} {
    body_.reserve(premise.size() + 1);
    body_.emplace_back(std::make_unique<LitCondLitGlobal>(state));
    std::ranges::move(premise, std::back_inserter(body_));
}

auto LitCondLitStrat::do_report(EvalContext const &ctx) -> bool {
    // NOTE: instantiation stops once the literal is false
    return state_->add_premise(ctx, std::span{body_}.subspan(1));
}

auto LitCondLitStrat::do_priority() const -> size_t {
    return 0;
}

void LitCondLitStrat::do_print_head(std::ostream &out) const {
    out << "#cond_lit(premise";
    print_vars(out, state_->vars_global());
    print_vars(out, state_->vars_local());
    out << ")";
}

void LitCondLitStrat::do_vars(VariableSet &vars, VarSelectMode mode) const {
    if (mode != VarSelectMode::provide) {
        state_->vars(vars, false);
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
    auto lin = Linearizer{mbr, EstimateFunction::average, EstimateSelector::pred, AssignmentHeuristic{}};
    auto queue = Queue{};
    lin.start(queue);
    lin.prepare(static_cast<InstanceCallback &>(*this), body_, state_->vars(true));
    auto insts = queue.release();
    assert(insts.size() == 1);
    return {std::make_unique<MatcherCondLitStrat>(*state_, std::move(insts.front())), std::nullopt};
}

auto LitCondLitStrat::do_score([[maybe_unused]] std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
    -> double {
    return 1;
}

auto LitCondLitStrat::do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> {
    return std::nullopt;
}

void LitCondLitStrat::do_print(std::ostream &out) const {
    out << "#cond_lit(lit";
    print_vars(out, state_->vars_global());
    out << ")";
}

auto LitCondLitStrat::do_output(EvalContext const &ctx, OutputLit &out) const -> bool {
    if (auto &atom = state_->find(ctx.ass()); !atom.is_fact()) {
        atom.uid(out.delayed(Sign::none, atom.uid()));
        return true;
    }
    return false;
}

auto LitCondLitStrat::do_copy() const -> ULit {
    ULitVec premise;
    premise.reserve(body_.size() - 1);
    for (auto const &lit : std::span{body_}.subspan(1)) {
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
    print_vars(out, state_->vars_global());
    if (type_ != StmCondLitType::empty) {
        print_vars(out, state_->vars_local());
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
            state_->base_premise().ensure(gen);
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
            if (auto it = state_->atom_find(ctx.ass()); !it.value().is_false()) {
                // By construction, the literal at the end of the body is the
                // conclusion. Using a condition here is the easiest way to
                // obtain an id for the conclusion. It would also be possible
                // to implement something to get an id for a single literal.
                // However, it is also possible to optimize small size
                // conditions, which should provide similar storage benefits
                // and keeps the interface simpler.
                auto fact = output_lits(ctx, body_, ctx.out().cond());
                state_->add_conclusion(ctx.ass(), it, ctx.out().cond_id(), fact);
            }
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
            if (state_->base_premise().has_update() && (index_ != stratified_index)) {
                queue.propagate(index_);
            }

            // note that atoms not blocked at this point are not added to the premise base
            // thus, we have to propagate here already
            if (state_->propagate() && state_->index() != stratified_index) {
                queue.propagate(state_->index());
            }
            break;
        }
        case StmCondLitType::conclusion: {
            // NOTE: the base of conditional literals only grows in
            // StateCondLit::propagate, which signals its own updates
            if (state_->propagate() && state_->index() != stratified_index) {
                queue.propagate(state_->index());
            }
            break;
        }
    }
}

auto StmCondLit::do_priority() const -> size_t {
    return prio_;
}

} // namespace CppClingo::Ground
