#include <clingo/ground/matcher.hh>
#include <clingo/ground/statement.hh>

#include <clingo/util/print.hh>

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

namespace CppClingo::Ground {

namespace {

class AssignmentAnalyzer {
  public:
    explicit AssignmentAnalyzer(size_t vars) : vars_{vars} {}
    //! Add an assignment depending on and providing the given variables.
    void add(VariableVec dep, VariableVec prv) {
        std::erase_if(dep, [this](auto var_idx) { return vars_[var_idx].bound; });
        if (dep.empty()) {
            propagate(prv);
        } else {
            vars_[dep.front()].nodes.emplace_back(nodes_.size());
            nodes_.emplace_back(0, std::move(dep), std::move(prv));
        }
    }

    //! Propagate the given variables.
    auto propagate(VariableVec const &vars) -> std::span<size_t const> {
        last_ = trail_.size();
        for (auto var_idx : vars) {
            bind_(var_idx);
        }
        auto extra = trail_.size();
        for (auto cur = last_; cur < trail_.size(); ++cur) {
            auto &var = vars_[trail_[cur]];
            std::erase_if(var.nodes, [&, this](auto node_idx) {
                auto &node = nodes_[node_idx];
                if (auto var_idx = update_(node)) {
                    assert(trail_[cur] != *var_idx);
                    vars_[*var_idx].nodes.emplace_back(node_idx);
                    return true;
                }
                for (auto var_idx : node.prv) {
                    bind_(var_idx);
                }
                return false;
            });
        }
        return {trail_.begin() + static_cast<std::ptrdiff_t>(extra), trail_.end()};
    }

    //! Undo the last propagate.
    void backtrack() {
        for (auto it = trail_.begin() + static_cast<std::ptrdiff_t>(last_), ie = trail_.end(); it != ie; ++it) {
            vars_[*it].bound = false;
        }
        trail_.resize(last_);
    }

  private:
    struct Var {
        std::vector<size_t> nodes;
        bool bound = false;
    };
    struct Node {
        size_t unbound;
        VariableVec dep;
        VariableVec prv;
    };

    //! Bind the given variable unless it is bound already.
    void bind_(size_t var_idx) {
        if (auto &var = vars_[var_idx]; !var.bound) {
            var.bound = true;
            trail_.emplace_back(var_idx);
        }
    }

    auto update_(Node &node) -> std::optional<size_t> {
        auto &dep = node.dep;
        for (size_t i = node.unbound + 1, e = dep.size(); i < e; ++i) {
            if (!vars_[dep[i]].bound) {
                node.unbound = i;
                return dep[i];
            }
        }
        for (size_t i = 0, e = node.unbound; i < e; ++i) {
            if (!vars_[dep[i]].bound) {
                node.unbound = i;
                return dep[i];
            }
        }
        return std::nullopt;
    }

    std::vector<Node> nodes_;
    std::vector<Var> vars_;
    VariableVec trail_;
    size_t last_ = 0;
};

//! Output the condition of a directive and report once if it is not a fact.
//!
//! Directives cannot be conditional, so their conditions are treated as true.
void output_condition(EvalContext const &ctx, ULitVec const &body, Location const &loc, bool &logged,
                      std::string_view name) {
    if (!output_lits(ctx, body, ctx.out().body()) && !logged && ctx.log().check(MessageCode::info)) {
        logged = true;
        CLINGO_REPORT_LOC(ctx.log(), info, loc)
            << "condition is not a fact:\n  the condition of the " << name << " directive is treated as true";
    }
}

//! Evaluate a term that must evaluate to a number.
//!
//! Other symbols are reported once and treated like undefined terms.
auto eval_number(EvalContext const &ctx, Term const &term, bool &logged) -> std::optional<Symbol> {
    auto sym = term.eval(ctx);
    if (sym && sym->type() != SymbolType::number) {
        std::ignore = expect(ctx, term.loc(), logged, "number expected (got ", *sym, ")");
        return std::nullopt;
    }
    return sym;
}

//! Names of constants and the values they stand for.
template <class T, size_t N> using ConstantMap = std::array<std::pair<std::string_view, T>, N>;

//! Evaluate a term that must evaluate to one of the given positive constants.
//!
//! Other symbols are reported once and treated like undefined terms.
template <class T, size_t N>
auto eval_constant(EvalContext const &ctx, Term const &term, bool &logged, ConstantMap<T, N> const &map,
                   std::string_view what) -> std::optional<T> {
    auto sym = term.eval(ctx);
    if (!sym) {
        return std::nullopt;
    }
    if (sym->type() == SymbolType::function && sym->args().empty() && !sym->has_classical_sign()) {
        auto it = std::ranges::find_if(map, [&sym](auto const &entry) { return sym->name() == entry.first; });
        if (it != map.end()) {
            return it->second;
        }
    }
    std::ignore = expect(ctx, term.loc(), logged, "unexpected ", what, " (got ", *sym, ")");
    return std::nullopt;
}

//! Print a statement in rule form for debugging.
void print_rule(std::ostream &out, Stm const &stm, std::span<size_t const> indices = {}) {
    out << "max: ";
    stm.print_head(out);
    if (!indices.empty()) {
        out << "[" << Util::p_range(indices, ",") << "]";
    }
    out << " :- " << Util::p_range(stm.body(), ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ".";
}

//! A literal binding the variables of a directive's atom to the atoms in its domain.
//!
//! The literal only binds variables and outputs nothing.
class LitDirectiveAtom : public Lit {
  public:
    LitDirectiveAtom(Term const &atom, AtomBase &base, size_t &offset) : atom_{&atom}, base_{&base}, offset_{&offset} {}

  private:
    void do_print(std::ostream &out) const override { out << *atom_; }

    [[nodiscard]] auto do_output([[maybe_unused]] EvalContext const &ctx, [[maybe_unused]] OutputLit &out) const
        -> bool override {
        return false;
    }

    [[nodiscard]] auto do_copy() const -> ULit override {
        return std::make_unique<LitDirectiveAtom>(*atom_, *base_, *offset_);
    }

    [[nodiscard]] auto do_domain() const -> bool override { return true; }

    [[nodiscard]] auto do_single_pass() const -> bool override { return true; }

    void do_vars(VariableSet &vars, VarSelectMode mode) const override {
        if (mode != VarSelectMode::depend) {
            atom_->vars(vars);
        }
    }

    [[nodiscard]] auto do_matcher(std::pmr::monotonic_buffer_resource &mbr, MatcherType type,
                                  std::vector<bool> const &bound)
        -> std::pair<UMatcher, std::optional<size_t>> override {
        return {make_atom_matcher(mbr, bound, *base_, *atom_, type, *offset_), std::nullopt};
    }

    [[nodiscard]] auto do_score(std::vector<bool> const &bound, [[maybe_unused]] double estimate) const
        -> double override {
        return atom_->score(static_cast<double>(base_->size()), bound);
    }

    [[nodiscard]] auto do_domain_size([[maybe_unused]] EstimateSelector sel) const -> std::optional<double> override {
        return static_cast<double>(base_->size());
    }

    [[nodiscard]] auto do_hash() const -> size_t override { return std::hash<LitDirectiveAtom const *>{}(this); }

    [[nodiscard]] auto do_equal_to(Lit const &other) const -> bool override { return this == &other; }

    Term const *atom_;
    AtomBase *base_;
    size_t *offset_;
};

} // namespace

void Linearizer::start(Queue &queue) {
    iqueue_ = &queue;
}

void Linearizer::prepare(InstanceCallback &cb, ULitVec const &body, VariableSet important, VariableVec const &outer) {
    rec_.clear();
    todos_.clear();
    todos_.emplace_back();
    auto i = size_t{0};
    // gather indices of recursive literals and extend important variables
    for (auto const &lit : body) {
        todos_.back().emplace_back(MatcherType::all_atoms);
        if (!lit->single_pass()) {
            rec_.emplace_back(i);
        }
        if (cb.is_important(i) && !lit->domain()) {
            lit->vars(important, VarSelectMode::all);
        }
        ++i;
    }
    // compute linearization
    todos_.reserve(rec_.size());
    for (auto i : rec_) {
        todos_.back()[i] = MatcherType::new_atoms;
        if (i != rec_.back()) {
            todos_.emplace_back(todos_.back());
            todos_.back()[i] = MatcherType::old_atoms;
        }
    }
    build_(body, outer);
    for (auto const &todo : todos_) {
        auto [inst, index] = order_(cb, todo, important, body, outer);
        iqueue_->insert(std::move(inst), index);
    }
}

void Linearizer::build_(ULitVec const &lits, VariableVec const &outer) {
    lit_map_.clear();
    var_map_.clear();
    auto vars = VariableSet{};
    // NOTE: outer variables might only occur outside of the literals, e.g.,
    // in the tuple of an aggregate element
    auto num_vars = outer.empty() ? size_t{0} : std::ranges::max(outer) + 1;
    auto collect = [&vars, &num_vars](auto const &lit, VarSelectMode mode) {
        vars.clear();
        lit->vars(vars, mode);
        for (auto var : vars) {
            num_vars = std::max(num_vars, var + 1);
        }
        return std::vector<size_t>(vars.begin(), vars.end());
    };
    lit_map_.reserve(lits.size());
    for (auto const &lit : lits) {
        auto dep = collect(lit, VarSelectMode::depend);
        auto prv = collect(lit, VarSelectMode::provide);
        lit_map_.emplace_back(0, std::move(dep), std::move(prv));
    }
    var_map_.resize(num_vars);
    for (size_t i = 0, n = lit_map_.size(); i < n; ++i) {
        for (auto var : std::get<1>(lit_map_[i])) {
            var_map_[var].emplace_back(i);
        }
    }
    // Estimate the size of domains that are not known yet, like the ones of
    // not-yet-grounded recursive literals, by combining the known domain sizes
    // in the body using the estimate function. This way, a recursive literal
    // with an empty domain is not mistaken for a trivially cheap one.
    estimate_ = 0;
    size_t num_selected = 0;
    for (auto const &lit : lits) {
        auto size = lit->domain_size(sel_);
        if (!size || *size <= 0) {
            continue;
        }
        ++num_selected;
        if (fun_ == EstimateFunction::maximum) {
            estimate_ = std::max(estimate_, *size);
        } else if (fun_ == EstimateFunction::minimum) {
            estimate_ = num_selected == 1 ? *size : std::min(estimate_, *size);
        } else if (fun_ == EstimateFunction::average) {
            estimate_ += *size;
        }
    }
    if (num_selected == 0) {
        // We set the estimate to a large fixed value to at least exploit some
        // structural information among the literals.
        estimate_ = default_estimate_size;
    } else if (fun_ == EstimateFunction::average) {
        estimate_ /= static_cast<double>(num_selected);
    }
}

auto Linearizer::order_(InstanceCallback &cb, std::vector<MatcherType> const &todo, VariableSet const &important,
                        ULitVec const &lits, VariableVec const &outer)
    -> std::pair<Instantiator, std::optional<size_t>> {
    auto inst = Instantiator{cb, var_map_.size(), lits.size()};
    size_t gen = 0;
    queue_.clear();
    // outer variables are bound from the start and no matcher provides them
    auto bound = std::vector<bool>(var_map_.size(), false);
    auto is_outer = std::vector<bool>(var_map_.size(), false);
    for (auto var : outer) {
        bound[var] = true;
        is_outer[var] = true;
    }
    // initialize the queue
    for (size_t i = 0, n = lit_map_.size(); i < n; ++i) {
        auto &[cur, dep, prv] = lit_map_[i];
        cur = std::ranges::count_if(dep, [&is_outer](auto var) { return !is_outer[var]; });
        if (cur == 0) {
            queue_.emplace_back(i, ++gen, 0);
        }
    }
    auto provided = std::vector<size_t>(var_map_.size(), 0);
    auto make_depend = [&provided, &bound, &is_outer](auto const &dep, auto const &prv) {
        auto res = std::vector<size_t>{};
        for (auto var : dep) {
            assert(var < provided.size());
            if (!is_outer[var]) {
                res.emplace_back(provided[var]);
            }
        }
        for (auto var : prv) {
            if (bound[var] && !is_outer[var]) {
                res.emplace_back(provided[var]);
            }
        }
        std::ranges::sort(res);
        res.erase(std::ranges::unique(res).begin(), res.end());
        return res;
    };
    // process the queue
    auto done = Util::unordered_set<Lit const *>{};
    done.reserve(lits.size());
    auto res_index = std::optional<size_t>{};
    // initialize the analyzer
    auto analyzer = AssignmentAnalyzer{var_map_.size()};
    std::ignore = analyzer.propagate(outer);
    for (size_t k = 0, n = lits.size(); k < n; ++k) {
        auto const &[cur, dep, prv] = lit_map_[k];
        // literals that provide no variables, like comparisons, cannot be used to propagate
        if (dep.empty() || prv.empty()) {
            continue;
        }
        if (assign_.direction == AssignmentDirection::penalty) {
            // Note: variables are deliberately swapped, see (*)
            analyzer.add(prv, dep);
        } else if (assign_.direction == AssignmentDirection::reward && lits[k]->functional()) {
            analyzer.add(dep, prv);
        }
    }
    for (size_t k = 0; !queue_.empty();) {
        // recompute score
        for (auto &[idx, ins, score] : queue_) {
            score = -1;
            // compute the assignments propagated by this choice of literal
            auto const &[cur, dep, prv] = lit_map_[idx];
            if (std::ranges::all_of(prv, [&bound](auto var) { return bound[var]; })) {
                // NOTE: literals that bind nothing are cheap checks and come
                // first unless they are expensive (like nested instantiations),
                // which is signaled by the maximum score; those come last
                if (lits[idx]->score(bound, estimate_) == std::numeric_limits<double>::max()) {
                    score = std::numeric_limits<double>::max();
                }
            } else {
                score = lits[idx]->score(bound, estimate_);
                if (score > 0 && assign_.direction != AssignmentDirection::none) {
                    auto extra = static_cast<double>(analyzer.propagate(prv).size());
                    analyzer.backtrack();
                    if (extra > 0 && assign_.direction == AssignmentDirection::penalty) {
                        // (*) each variable an assignment depends on increases the score
                        score *= 1.0 + extra;
                    } else if (extra > 0 && score > 1) {
                        // the score approximates the cost per newly bound variable, which
                        // is spread over the variables assignments compute, too
                        auto num =
                            static_cast<double>(std::ranges::count_if(prv, [&bound](auto var) { return !bound[var]; }));
                        score = std::pow(score, num / (num + extra));
                    }
                }
            }
        }
        // get minimum element in queue (breaking ties using insertion order)
        auto pred = [&](auto const &ei, auto const &ej) -> bool {
            auto si = get<2>(ei);
            auto sj = get<2>(ej);
            auto ti = todo[get<0>(ei)];
            auto tj = todo[get<0>(ej)];
            if ((ti == MatcherType::new_atoms || tj == MatcherType::new_atoms) && (si >= 0 && sj >= 0)) {
                assert(ti != tj);
                return ti < tj;
            }
            return std::tie(si, get<1>(ei)) < std::tie(sj, get<1>(ej));
        };
        std::iter_swap(queue_.rbegin(), std::ranges::min_element(std::ranges::reverse_view(queue_), pred));
        auto i = get<0>(queue_.back());
        queue_.pop_back();
        // skip if an equivalent matcher has already been added (i.e., X=Y and Y=X)
        if (!done.emplace(lits[i].get()).second && todo[i] == MatcherType::all_atoms) {
            continue;
        }
        auto [matcher, index] = lits[i]->matcher(*mbr_, todo[i], bound);
        if (index) {
            res_index = index;
        }
        auto const &[cur, dep, prv] = lit_map_[i];
        inst.add(std::move(matcher), make_depend(dep, prv));
        if (assign_.dynamic) {
            // the provided variables stay bound for the remaining choices
            std::ignore = analyzer.propagate(prv);
        }
        for (auto var : prv) {
            if (bound[var]) {
                continue;
            }
            assert(var < var_map_.size());
            for (auto j : var_map_[var]) {
                if (--std::get<0>(lit_map_[j]) == 0) {
                    queue_.emplace_back(j, ++gen, 0);
                }
            }
            provided[var] = k;
            bound[var] = true;
        }
        ++k;
    }
    inst.finalize(make_depend(important, std::vector<size_t>{}));
    return {std::move(inst), res_index};
}

namespace {

//! Add the variables of the given heads.
void head_vars(RuleHeadVec const &heads, VariableSet &vars) {
    for (auto const &head : heads) {
        head.term->vars(vars);
    }
}

//! Update the generations of the bases of the given heads.
void head_init(RuleHeadVec const &heads, size_t gen) {
    for (auto const &head : heads) {
        head.base->update(gen);
    }
}

//! Propagate the indices of the bases of the given heads that have updates.
void head_propagate(RuleHeadVec const &heads, Queue &queue) {
    for (auto const &head : heads) {
        if (head.base->has_update()) {
            for (auto idx : head.indices) {
                queue.propagate(idx);
            }
        }
    }
}

//! Print the given heads separated by semicolons.
void head_print(std::ostream &out, RuleHeadVec const &heads) {
    out << Util::p_range(heads, "; ", [](std::ostream &out, auto const &head) { out << *head.term; });
}

//! Collect the indices of the given heads for printing.
auto head_indices(RuleHeadVec const &heads) -> std::vector<size_t> {
    auto res = std::vector<size_t>{};
    for (auto const &head : heads) {
        res.insert(res.end(), head.indices.begin(), head.indices.end());
    }
    std::ranges::sort(res);
    res.erase(std::ranges::unique(res).begin(), res.end());
    return res;
}

//! Check if the given atom is among the output heads.
auto contains_head(std::span<OutputStm::HeadAtom const> out, Symbol atom) -> bool {
    return std::ranges::find(out, atom, [](auto const &head) { return head.first; }) != out.end();
}

} // namespace

void StmRule::init_() {
    for (auto &head : heads_) {
        body_.emplace_back(std::make_unique<LitFactCheck>(*head.base, *head.term, head.atom));
    }
}

void StmRule::do_print_head(std::ostream &out) const {
    head_print(out, heads_);
}

void StmRule::do_print(std::ostream &out) const {
    print_rule(out, *this, head_indices(heads_));
}

auto StmRule::do_body() const -> ULitVec const & {
    return body_;
}

auto StmRule::do_important() const -> VariableSet {
    auto important = VariableSet{};
    head_vars(heads_, important);
    return important;
}

void StmRule::do_init(size_t gen) {
    head_init(heads_, gen);
}

auto StmRule::do_report(EvalContext const &ctx) -> bool {
    auto body_fact = output_lits(ctx, body_, ctx.out().body());
    // NOTE: the fact checks in the body evaluated the heads
    out_.clear();
    auto unique = std::ranges::count_if(heads_, [this](auto const &head) {
        if (contains_head(out_, head.atom)) {
            return false;
        }
        out_.emplace_back(head.atom, 0);
        return true;
    });
    auto fact = body_fact && unique == 1;
    auto it = out_.begin();
    for (auto const &head : heads_) {
        if (it != out_.end() && it->first == head.atom) {
            it->second = head.base
                             ->add(head.atom, fact ? StateAtom::fact : StateAtom::derived,
                                   [&ctx, fact] { return ctx.out().uid(fact); })
                             .first.value()
                             .id;
            ++it;
        }
    }
    ctx.out().rule(out_, false);
    return !heads_.empty() || !body_fact;
}

void StmRule::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    head_propagate(heads_, queue);
}

// definition of StmChoiceRule

void StmChoiceRule::do_print_head(std::ostream &out) const {
    out << "{ ";
    head_print(out, heads_);
    out << " }";
}

void StmChoiceRule::do_print(std::ostream &out) const {
    print_rule(out, *this, head_indices(heads_));
}

auto StmChoiceRule::do_body() const -> ULitVec const & {
    return body_;
}

auto StmChoiceRule::do_important() const -> VariableSet {
    auto important = VariableSet{};
    head_vars(heads_, important);
    return important;
}

void StmChoiceRule::do_init(size_t gen) {
    head_init(heads_, gen);
}

auto StmChoiceRule::do_report(EvalContext const &ctx) -> bool {
    // drop heads that are facts
    // NOTE: the heads of plain elements can always be evaluated
    out_.clear();
    for (auto &head : heads_) {
        auto atom = head.term->eval(ctx);
        assert(atom.has_value());
        if (!head.base->is_fact(*atom) && !contains_head(out_, *atom)) {
            head.atom = *atom;
            out_.emplace_back(*atom, 0);
        } else {
            head.atom = SymbolStore::sup();
        }
    }
    if (out_.empty()) {
        return true;
    }
    output_lits(ctx, body_, ctx.out().body());
    auto it = out_.begin();
    for (auto const &head : heads_) {
        if (it != out_.end() && it->first == head.atom) {
            it->second =
                head.base->add(head.atom, StateAtom::derived, [&ctx] { return ctx.out().uid(false); }).first.value().id;
            ++it;
        }
    }
    ctx.out().rule(out_, true);
    return true;
}

void StmChoiceRule::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    head_propagate(heads_, queue);
}

// definition of StmExternal

void StmExternal::init_() {
    class LitExternalCheck : public LitCheck {
      public:
        explicit LitExternalCheck(StmExternal &stm) : stm_{&stm} {}

      private:
        [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override {
            if (auto atom = stm_->atom_->eval(ctx); atom && !stm_->base_->is_fact(*atom)) {
                stm_->res_atom_ = *atom;
            } else {
                return false;
            }
            if (!stm_->type_) {
                stm_->res_type_ = ExternalType::false_;
                return true;
            }
            static constexpr auto types = ConstantMap<ExternalType, 4>{
                {
                    {"true", ExternalType::true_},
                    {"false", ExternalType::false_},
                    {"free", ExternalType::free},
                    {"release", ExternalType::release},
                },
            };
            if (auto type = eval_constant(ctx, *stm_->type_, logged_, types, "external type")) {
                stm_->res_type_ = *type;
                return true;
            }
            return false;
        }
        void do_vars(VariableSet &vars, VarSelectMode mode) const override {
            if (mode != VarSelectMode::provide) {
                auto important = stm_->important();
                vars.insert(important.begin(), important.end());
            }
        }
        void do_print(std::ostream &out) const override {
            out << "#check(" << *stm_->atom_;
            if (stm_->type_) {
                out << "," << *stm_->type_;
            }
            out << ")";
        }
        [[nodiscard]] auto do_copy() const -> ULit override { return std::make_unique<LitExternalCheck>(*stm_); }

        StmExternal *stm_;
        bool logged_ = false;
    };
    body_.emplace_back(std::make_unique<LitExternalCheck>(*this));
}

void StmExternal::do_print_head(std::ostream &out) const {
    out << "#external " << *atom_;
}

void StmExternal::do_print(std::ostream &out) const {
    print_rule(out, *this, indices_);
    if (type_) {
        out << " [" << *type_ << "]";
    }
}

auto StmExternal::do_body() const -> ULitVec const & {
    return body_;
}

auto StmExternal::do_important() const -> VariableSet {
    VariableSet important;
    atom_->vars(important);
    if (type_) {
        type_->vars(important);
    }
    return important;
}

void StmExternal::do_init(size_t gen) {
    base_->update(gen);
}

auto StmExternal::do_report(EvalContext const &ctx) -> bool {
    output_condition(ctx, body_, loc_, logged_, "#external");
    auto it = base_->add(res_atom_, StateAtom::derived, [&ctx] { return ctx.out().uid(); }).first;
    ctx.out().external(res_atom_, it.value().id, res_type_);
    return true;
}

void StmExternal::do_propagate([[maybe_unused]] SymbolStore &store, [[maybe_unused]] OutputStm &out, Queue &queue) {
    // Consider adding the propagation to the instantiator...
    if (base_->has_update()) {
        for (auto const &idx : indices_) {
            queue.propagate(idx);
        }
    }
}

// definition of StmWeakConstraint

void StmWeakConstraint::init_() {
    class LitTupleCheck : public LitCheck {
      public:
        explicit LitTupleCheck(StmWeakConstraint &stm) : stm_{&stm} {}

      private:
        [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override {
            if (auto weight = eval_number(ctx, *stm_->weight_, logged_)) {
                stm_->res_weight_ = *weight;
            } else {
                return false;
            }
            if (stm_->prio_) {
                if (auto prio = eval_number(ctx, *stm_->prio_, logged_)) {
                    stm_->res_prio_ = *prio;
                } else {
                    return false;
                }
            }
            stm_->res_terms_.clear();
            for (auto const &term : stm_->terms_) {
                if (auto sym = term->eval(ctx)) {
                    stm_->res_terms_.emplace_back(*sym);
                } else {
                    return false;
                }
            }
            return true;
        }
        void do_vars(VariableSet &vars, VarSelectMode mode) const override {
            if (mode != VarSelectMode::provide) {
                auto important = stm_->important();
                vars.insert(important.begin(), important.end());
            }
        }
        void do_print(std::ostream &out) const override {
            out << "#check(" << *stm_->weight_;
            if (stm_->prio_) {
                out << "@" << *stm_->prio_;
            }
            for (auto const &term : stm_->terms_) {
                out << "," << *term;
            }
            out << ")";
        }
        [[nodiscard]] auto do_copy() const -> ULit override { return std::make_unique<LitTupleCheck>(*stm_); }

        StmWeakConstraint *stm_;
        bool logged_ = false;
    };
    res_terms_.reserve(terms_.size());
    body_.emplace_back(std::make_unique<LitTupleCheck>(*this));
}

void StmWeakConstraint::do_print(std::ostream &out) const {
    out << "max: ";
    out << " :~ " << Util::p_range(body_, ", ", [](std::ostream &out, auto const &lit) { out << *lit; }) << ". ";
    print_head(out);
}

auto StmWeakConstraint::do_body() const -> ULitVec const & {
    return body_;
}

auto StmWeakConstraint::do_important() const -> VariableSet {
    VariableSet vars;
    weight_->vars(vars);
    if (prio_) {
        prio_->vars(vars);
    }
    for (auto const &term : terms_) {
        term->vars(vars);
    }
    return vars;
}

void StmWeakConstraint::do_print_head(std::ostream &out) const {
    out << "[" << *weight_;
    if (prio_) {
        out << "@" << *prio_;
    }
    for (auto const &term : terms_) {
        out << "," << *term;
    }
    out << "]";
}

auto StmWeakConstraint::do_report(EvalContext const &ctx) -> bool {
    output_lits(ctx, body_, ctx.out().body());
    ctx.out().weak_constraint(res_weight_.num(), prio_ ? &res_prio_.num() : nullptr, res_terms_);
    return true;
}

// definition of StmHeuristic

void StmHeuristic::init_() {
    class LitHeuristicCheck : public LitCheck {
      public:
        explicit LitHeuristicCheck(StmHeuristic &stm) : stm_{&stm} {}

      private:
        [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override {
            if (auto weight = eval_number(ctx, *stm_->weight_, logged_)) {
                stm_->res_weight_ = *weight;
            } else {
                return false;
            }
            if (stm_->prio_) {
                if (auto prio = eval_number(ctx, *stm_->prio_, logged_)) {
                    stm_->res_prio_ = *prio;
                } else {
                    return false;
                }
            }
            static constexpr auto types = ConstantMap<HeuristicType, 6>{
                {
                    {"factor", HeuristicType::factor},
                    {"false", HeuristicType::false_},
                    {"init", HeuristicType::init},
                    {"level", HeuristicType::level},
                    {"sign", HeuristicType::sign},
                    {"true", HeuristicType::true_},
                },
            };
            if (auto type = eval_constant(ctx, *stm_->type_, logged_, types, "heuristic modifier")) {
                stm_->res_type_ = *type;
                return true;
            }
            return false;
        }
        void do_vars(VariableSet &vars, VarSelectMode mode) const override {
            if (mode != VarSelectMode::provide) {
                stm_->weight_->vars(vars);
                if (stm_->prio_) {
                    stm_->prio_->vars(vars);
                }
                stm_->type_->vars(vars);
            }
        }
        void do_print(std::ostream &out) const override {
            out << "#check(" << *stm_->weight_;
            if (stm_->prio_) {
                out << "@" << *stm_->prio_;
            }
            out << "," << *stm_->type_ << ")";
        }
        [[nodiscard]] auto do_copy() const -> ULit override { return std::make_unique<LitHeuristicCheck>(*stm_); }

        StmHeuristic *stm_;
        bool logged_ = false;
    };

    body_.emplace_back(std::make_unique<LitDirectiveAtom>(*atom_, *base_, offset_));
    body_.emplace_back(std::make_unique<LitHeuristicCheck>(*this));
}

void StmHeuristic::do_print(std::ostream &out) const {
    print_rule(out, *this);
}

auto StmHeuristic::do_body() const -> ULitVec const & {
    return body_;
}

auto StmHeuristic::do_important() const -> VariableSet {
    VariableSet vars;
    atom_->vars(vars);
    weight_->vars(vars);
    if (prio_) {
        prio_->vars(vars);
    }
    type_->vars(vars);
    return vars;
}

void StmHeuristic::do_print_head(std::ostream &out) const {
    out << "#heuristic " << *atom_ << " [" << *weight_;
    if (prio_) {
        out << "@" << *prio_;
    }
    out << "," << *type_ << "]";
}

auto StmHeuristic::do_report(EvalContext const &ctx) -> bool {
    output_lits(ctx, body_, ctx.out().body());
    auto atom = base_->nth(offset_);
    ctx.out().heuristic(atom.key(), atom.value().id, res_weight_.num(), prio_ ? &res_prio_.num() : nullptr, res_type_);
    return true;
}

// definition of StmEdge

void StmEdge::init_() {
    class LitEdgeCheck : public LitCheck {
      public:
        explicit LitEdgeCheck(StmEdge &stm) : stm_{&stm} {}

      private:
        [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override {
            if (auto src = stm_->src_->eval(ctx)) {
                stm_->res_src_ = *src;
            } else {
                return false;
            }
            if (auto dst = stm_->dst_->eval(ctx)) {
                stm_->res_dst_ = *dst;
            } else {
                return false;
            }
            return true;
        }
        void do_vars(VariableSet &vars, VarSelectMode mode) const override {
            if (mode != VarSelectMode::provide) {
                auto important = stm_->important();
                vars.insert(important.begin(), important.end());
            }
        }
        void do_print(std::ostream &out) const override {
            out << "#check(" << *stm_->src_ << "," << *stm_->dst_ << ")";
        }
        [[nodiscard]] auto do_copy() const -> ULit override { return std::make_unique<LitEdgeCheck>(*stm_); }

        StmEdge *stm_;
    };
    body_.emplace_back(std::make_unique<LitEdgeCheck>(*this));
}

void StmEdge::do_print(std::ostream &out) const {
    print_rule(out, *this);
}

auto StmEdge::do_body() const -> ULitVec const & {
    return body_;
}

auto StmEdge::do_important() const -> VariableSet {
    VariableSet vars;
    src_->vars(vars);
    dst_->vars(vars);
    return vars;
}

void StmEdge::do_print_head(std::ostream &out) const {
    out << "#edge (" << *src_ << "," << *dst_ << ")";
}

auto StmEdge::do_report(EvalContext const &ctx) -> bool {
    output_lits(ctx, body_, ctx.out().body());
    ctx.out().edge(res_src_, res_dst_);
    return true;
}

// definition of StmShow

void StmShow::init_() {
    class LitShowCheck : public LitCheck {
      public:
        explicit LitShowCheck(StmShow &stm) : stm_{&stm} {}

      private:
        [[nodiscard]] auto do_check(EvalContext const &ctx) -> bool override {
            if (auto term = stm_->term_->eval(ctx)) {
                stm_->res_term_ = *term;
                return true;
            }
            return false;
        }
        void do_vars(VariableSet &vars, VarSelectMode mode) const override {
            if (mode != VarSelectMode::provide) {
                auto important = stm_->important();
                vars.insert(important.begin(), important.end());
            }
        }
        void do_print(std::ostream &out) const override { out << "#check(" << *stm_->term_ << ")"; }
        [[nodiscard]] auto do_copy() const -> ULit override { return std::make_unique<LitShowCheck>(*stm_); }

        StmShow *stm_;
    };
    body_.emplace_back(std::make_unique<LitShowCheck>(*this));
}

void StmShow::do_print(std::ostream &out) const {
    print_rule(out, *this);
}

auto StmShow::do_body() const -> ULitVec const & {
    return body_;
}

auto StmShow::do_important() const -> VariableSet {
    VariableSet vars;
    term_->vars(vars);
    return vars;
}

void StmShow::do_print_head(std::ostream &out) const {
    out << "#show " << *term_;
}

auto StmShow::do_report(EvalContext const &ctx) -> bool {
    output_lits(ctx, body_, ctx.out().body());
    ctx.out().show_term(res_term_);
    return true;
}

// definition of StmProject

void StmProject::init_() {
    body_.emplace_back(std::make_unique<LitDirectiveAtom>(*atom_, *base_, offset_));
}

void StmProject::do_print(std::ostream &out) const {
    print_rule(out, *this);
}

auto StmProject::do_body() const -> ULitVec const & {
    return body_;
}

auto StmProject::do_important() const -> VariableSet {
    VariableSet vars;
    atom_->vars(vars);
    return vars;
}

void StmProject::do_print_head(std::ostream &out) const {
    out << "#project " << *atom_;
}

auto StmProject::do_report(EvalContext const &ctx) -> bool {
    output_condition(ctx, body_, loc_, logged_, "#project");
    auto atom = base_->nth(offset_);
    ctx.out().project(atom.key(), atom.value().id);
    return true;
}

} // namespace CppClingo::Ground
