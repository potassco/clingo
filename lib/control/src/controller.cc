#include "clingo/control/controller.hh"

#include "clingo/control/base.hh"
#include "clingo/control/grounder.hh"

#include "clingo/output/backend.hh"
#include "clingo/output/text.hh"

#include <clasp/clasp_facade.h>
#include <clasp/cli/clasp_options.h>
#include <clasp/shared_context.h>
#include <clasp/solver.h>

#include <potassco/aspif.h>
#include <potassco/convert.h>
#include <potassco/platform.h>
#include <potassco/reify.h>
#include <potassco/smodels.h>
#include <potassco/theory_data.h>

#include <atomic>
#include <cstdio>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace CppClingo::Control {

namespace {

//! Implementation of the backend interface.
//!
//! This implementation forwards grounded statements to a
//! Potassco::AbstractProgram. The implementation leaves the management of term
//! ids for show statements to derived classes.
//!
//! @note Maximum literal tracking is not required by all derived classes. For
//! example, base classes using Clasp's LogicProgram, can use the tracking
//! provided by this classes. We still implement it here for simplicity. The
//! performance overhead should be negligible.
class AbstractProgramBackendImpl : public ProgramBackend, public TheoryBackend {
  public:
    explicit AbstractProgramBackendImpl(Potassco::AbstractProgram &prg) : prg_{&prg} {}

    //! Map a symbol to its output term id.
    auto term_id(Symbol sym) -> prg_id_t { return do_term_id(sym); }

    //! Associate a symbol with an output term id.
    void term_id(Symbol sym, prg_id_t id) { do_term_id(sym, id); }

    //! Convert a symbol to its string representation.
    auto as_str(Symbol sym) -> std::string_view {
        buf_.reset();
        buf_ << sym;
        return buf_.view();
    }

  protected:
    auto program() -> Potassco::AbstractProgram & { return *prg_; }

    void do_preamble([[maybe_unused]] unsigned major, [[maybe_unused]] unsigned minor,
                     [[maybe_unused]] unsigned revision, bool incremental) override {
        prg_->initProgram(incremental);
    }

    void do_begin_step() override { prg_->beginStep(); }
    void do_end_ground() override {}
    void do_end_step() override { prg_->endStep(); }

    void do_rule(PrgLitSpan head, PrgLitSpan body, bool choice) override {
        prg_->rule(choice ? Potassco::HeadType::choice : Potassco::HeadType::disjunctive, as_atoms_(head),
                   as_lits_(body));
    }

    void do_bd_aggr(PrgLitSpan head, WeightedPrgLitSpan body, prg_weight_t bound, bool choice) override {
        assert(bound > 0);
        prg_->rule(choice ? Potassco::HeadType::choice : Potassco::HeadType::disjunctive, as_atoms_(head), bound,
                   as_wlits_(body));
    }

    void do_edge(prg_id_t u, prg_id_t v, PrgLitSpan body) override {
        prg_->acycEdge(static_cast<int>(u), static_cast<int>(v), as_lits_(body));
    }

    void do_heuristic(prg_lit_t atom, int32_t weight, int32_t prio, HeuristicType type, PrgLitSpan body) override {
        static_assert(static_cast<unsigned>(CppClingo::HeuristicType::init) ==
                      static_cast<unsigned>(Clasp::DomModType::init));
        static_assert(static_cast<unsigned>(CppClingo::HeuristicType::factor) ==
                      static_cast<unsigned>(Clasp::DomModType::factor));
        static_assert(static_cast<unsigned>(CppClingo::HeuristicType::false_) ==
                      static_cast<unsigned>(Clasp::DomModType::false_));
        static_assert(static_cast<unsigned>(CppClingo::HeuristicType::level) ==
                      static_cast<unsigned>(Clasp::DomModType::level));
        static_assert(static_cast<unsigned>(CppClingo::HeuristicType::sign) ==
                      static_cast<unsigned>(Clasp::DomModType::sign));
        static_assert(static_cast<unsigned>(CppClingo::HeuristicType::true_) ==
                      static_cast<unsigned>(Clasp::DomModType::true_));
        prg_->heuristic(as_atom_(atom), static_cast<Clasp::DomModType>(type), weight, prio, as_lits_(body));
    }

    void do_external(prg_lit_t atom, ExternalType type) override {
        static_assert(static_cast<unsigned>(ExternalType::free) == static_cast<unsigned>(Potassco::TruthValue::free));
        static_assert(static_cast<unsigned>(ExternalType::true_) == static_cast<unsigned>(Potassco::TruthValue::true_));
        static_assert(static_cast<unsigned>(ExternalType::false_) ==
                      static_cast<unsigned>(Potassco::TruthValue::false_));
        static_assert(static_cast<unsigned>(ExternalType::release) ==
                      static_cast<unsigned>(Potassco::TruthValue::release));
        prg_->external(as_atom_(atom), static_cast<Potassco::TruthValue>(type));
    }

    void do_project(PrgLitSpan atoms) override { prg_->project(as_atoms_(atoms)); }

    void do_assume(PrgLitSpan literals) override { prg_->assume(as_lits_(literals)); }

    void do_minimize(prg_weight_t priority, WeightedPrgLitSpan body) override {
        prg_->minimize(priority, as_wlits_(body));
    }

    void do_show_term(Symbol sym, prg_id_t id) override {
        term_id(sym, id);
        prg_->outputTerm(id, as_str(sym));
    }

    void do_show_term(Symbol sym, PrgLitSpan body) override { show_term(term_id(sym), as_lits_(body)); }

    void do_show_term(prg_id_t id, PrgLitSpan body) override { prg_->output(id, as_lits_(body)); }

    void do_show_atom(Symbol sym, prg_lit_t lit) override { prg_->outputAtom(as_atom_(lit), as_str(sym)); }

    void do_num(prg_id_t id, int32_t num) override { prg_->theoryTerm(id, num); }

    void do_str(prg_id_t id, std::string_view str) override { prg_->theoryTerm(id, str); }

    void do_fun(prg_id_t id, prg_id_t name, PrgIdSpan args) override {
        assert(!args.empty());
        prg_->theoryTerm(id, static_cast<int>(name), args);
    }

    void do_tup(prg_id_t id, TheoryTermTupleType type, PrgIdSpan args) override {
        prg_->theoryTerm(id, static_cast<int>([type] {
                             switch (type) {
                                 case TheoryTermTupleType::tuple: {
                                     return Potassco::TupleType::paren;
                                 }
                                 case TheoryTermTupleType::list: {
                                     return Potassco::TupleType::bracket;
                                 }
                                 case TheoryTermTupleType::set: {
                                     return Potassco::TupleType::brace;
                                 }
                             }
                             Util::unreachable();
                         }()),
                         args);
    }

    void do_elem(prg_id_t id, PrgIdSpan terms, PrgLitSpan cond) override {
        prg_->theoryElement(id, terms, as_lits_(cond));
    }

    void do_atom(prg_lit_t lit_or_zero, prg_id_t name, PrgIdSpan elems,
                 std::optional<std::pair<prg_id_t, prg_id_t>> guard) override {
        auto atom_or_zero = lit_or_zero != 0 ? as_atom_(lit_or_zero) : 0;
        if (guard) {
            prg_->theoryAtom(atom_or_zero, name, elems, guard->first, guard->second);
        } else {
            prg_->theoryAtom(atom_or_zero, name, elems);
        }
    }

    auto do_next_lit() -> prg_lit_t override {
        if (max_lit_ < prg_lit_max) {
            return ++max_lit_;
        }
        throw std::range_error("number of literals exhausted");
    }

  private:
    virtual auto do_term_id(Symbol sym) -> prg_id_t = 0;

    virtual void do_term_id(Symbol sym, prg_id_t id) = 0;

    auto as_atom_(prg_lit_t lit) -> Potassco::Atom_t {
        assert(lit > 0 && lit <= prg_lit_max);
        max_lit_ = std::max(max_lit_, lit);
        return lit;
    }

    auto as_lit_(prg_lit_t lit) -> Potassco::Lit_t {
        assert(lit != 0 && lit >= prg_lit_min && lit <= prg_lit_max);
        max_lit_ = std::max(max_lit_, std::abs(lit));
        return lit;
    }
    auto as_lits_(PrgLitSpan body) -> Potassco::LitSpan {
        for (auto lit : body) {
            as_lit_(lit);
        }
        return body;
    }

    auto as_atoms_(PrgLitSpan lits) -> Potassco::AtomSpan {
        atoms_.clear();
        for (auto const &lit : lits) {
            atoms_.push_back(as_atom_(lit));
        }
        return atoms_;
    }

    auto as_wlits_(WeightedPrgLitSpan wlits) -> Potassco::WeightLitSpan {
        wlits_.clear();
        for (auto const &[lit, weight] : wlits) {
            wlits_.emplace_back(as_lit_(lit), weight);
        }
        return wlits_;
    }

    Potassco::AbstractProgram *prg_;
    Util::OutputBuffer buf_;
    std::vector<Potassco::Atom_t> atoms_;
    std::vector<Potassco::WeightLit> wlits_;
    prg_lit_t max_lit_{0};
};

class PotasscoBackend : public AbstractProgramBackendImpl {
  public:
    PotasscoBackend(Potassco::AbstractProgram &prg, TermBaseMap &terms)
        : AbstractProgramBackendImpl{prg}, terms_{&terms} {}

  private:
    auto do_fact_lit() -> std::optional<prg_lit_t> override {
        return fact_ != 0 ? std::optional{static_cast<prg_lit_t>(fact_)} : std::nullopt;
    }

    void do_rule(PrgLitSpan head, PrgLitSpan body, bool choice) override {
        if (fact_ == 0 && !choice && head.size() == 1 && body.empty()) {
            fact_ = head[0];
        }
        AbstractProgramBackendImpl::do_rule(head, body, choice);
    }

    auto do_term_id(Symbol sym) -> prg_id_t override {
        return terms_->add(sym, [&] {
            if (next_term_id_ < std::numeric_limits<prg_id_t>::max()) {
                auto ret = static_cast<prg_id_t>(next_term_id_++);
                program().outputTerm(ret, as_str(sym));
                return ret;
            }
            throw std::range_error("number of terms exhausted");
        });
    }

    void do_term_id(Symbol sym, prg_id_t id) override {
        terms_->add(sym, id);
        // NOTE: fresh ids must not collide with the given ones
        next_term_id_ = std::max(next_term_id_, uint64_t{id} + 1);
    }

    prg_id_t fact_{0};
    //! The next fresh term id (wider than ids to represent exhaustion).
    uint64_t next_term_id_{0};
    TermBaseMap *terms_;
};

//! The atoms passed to clasp as shown or projected.
//!
//! clasp only marks these atoms when preparing a search, so the record answers
//! base queries right after grounding.
class OutputAtoms {
  public:
    //! Record a shown atom.
    void show(prg_lit_t atom) { set_(shown_, atom); }
    //! Record projected atoms.
    void project(PrgLitSpan atoms) {
        for (auto atom : atoms) {
            set_(projected_, atom);
        }
    }
    //! Forget the projected atoms.
    void clear_projected() { projected_.clear(); }

    //! Check whether the atom has been shown.
    [[nodiscard]] auto is_shown(prg_lit_t atom) const -> bool { return test_(shown_, atom); }
    //! Check whether the atom has been projected.
    [[nodiscard]] auto is_projected(prg_lit_t atom) const -> bool { return test_(projected_, atom); }

  private:
    static void set_(std::vector<bool> &atoms, prg_lit_t atom) {
        assert(atom > 0);
        auto idx = static_cast<size_t>(atom);
        if (idx >= atoms.size()) {
            atoms.resize(idx + 1);
        }
        atoms[idx] = true;
    }

    static auto test_(std::vector<bool> const &atoms, prg_lit_t atom) -> bool {
        auto idx = static_cast<size_t>(atom);
        return idx < atoms.size() && atoms[idx];
    }

    std::vector<bool> shown_;
    std::vector<bool> projected_;
};

class ProgramBackendImpl : public AbstractProgramBackendImpl {
  public:
    ProgramBackendImpl(Potassco::AbstractProgram &program, Clasp::Asp::LogicProgram &prg, TermBaseMap &terms,
                       OutputAtoms &outputs)
        : AbstractProgramBackendImpl{program}, prg_{&prg}, terms_{&terms}, outputs_{&outputs} {}

  private:
    void do_show_atom(Symbol sym, prg_lit_t lit) override {
        AbstractProgramBackendImpl::do_show_atom(sym, lit);
        outputs_->show(lit);
    }

    void do_project(PrgLitSpan atoms) override {
        AbstractProgramBackendImpl::do_project(atoms);
        outputs_->project(atoms);
    }

    auto do_next_lit() -> prg_lit_t override {
        if (auto lit = prg_->newAtom(); std::cmp_less_equal(lit, prg_lit_max)) {
            return static_cast<prg_lit_t>(lit);
        }
        throw std::range_error("number of literals exhausted");
    }

    auto do_fact_lit() -> std::optional<prg_lit_t> override {
        if (auto atom = prg_->factAtom(); atom != 0) {
            return Potassco::lit(atom);
        }
        return std::nullopt;
    }

    auto do_term_id(Symbol sym) -> prg_id_t override {
        return terms_->add(sym, [&] { return prg_->newShowTerm(as_str(sym)); });
    }

    void do_term_id(Symbol sym, prg_id_t id) override { terms_->add(sym, id); }

    Clasp::Asp::LogicProgram *prg_;
    TermBaseMap *terms_;
    OutputAtoms *outputs_;
};

//! The symbols added to a model by the user.
//!
//! NOTE: the symbols are referenced because callers like the Python API do
//! not keep them alive while the model is printed.
class ModelExtend : public Clasp::OutputTable::Theory {
  public:
    ModelExtend() = default;
    ModelExtend(ModelExtend const &other) = delete;
    ModelExtend(ModelExtend &&other) = delete;
    auto operator=(ModelExtend const &other) -> ModelExtend & = delete;
    auto operator=(ModelExtend &&other) -> ModelExtend & = delete;
    ~ModelExtend() override { clear(); }

    auto first([[maybe_unused]] const Clasp::Model &m) -> char const * override {
        if (!std::exchange(sorted_, true)) {
            std::ranges::sort(syms_);
        }
        index_ = 0;
        return next();
    }
    auto next() -> char const * override {
        if (index_ < syms_.size()) {
            buf_.reset();
            buf_ << syms_[index_++];
            return buf_.c_str();
        }
        return nullptr;
    }
    void clear() {
        for (auto const &sym : syms_) {
            sym.release();
        }
        syms_.clear();
        sorted_ = true;
    }
    void add(SymbolSpan symbols) {
        // NOTE: references are only taken once the symbols are stored
        syms_.reserve(syms_.size() + symbols.size());
        for (auto const &sym : symbols) {
            sym.acquire();
        }
        syms_.insert(syms_.end(), symbols.begin(), symbols.end());
        sorted_ = sorted_ && std::ranges::is_sorted(syms_);
    }
    [[nodiscard]] auto symbols() const -> SymbolSpan { return syms_; }

  private:
    Util::OutputBuffer buf_;
    SymbolVec syms_;
    size_t index_ = 0;
    bool sorted_ = true;
};

//! Check whether an atom is a fact.
//!
//! @param prg the program defining facts
//! @param slv the solver whose top-level assignment is used (may be null)
//! @param atom the program atom
//! @return whether the atom is a fact
auto atom_is_fact(Clasp::Asp::LogicProgram const &prg, Clasp::Solver const *slv, prg_lit_t atom) -> bool {
    if (prg.isFact(atom)) {
        return true;
    }
    // NOTE: atoms of the current step only have solver literals once the
    // program is frozen
    if (slv == nullptr || !prg.validAtom(atom) || !(prg.frozen() || prg.isOld(atom))) {
        return false;
    }
    auto lit = prg.getLiteral(Clasp::Asp::id(atom));
    return slv->topValue(lit.var()) == Clasp::trueValue(lit);
}

//! Implementation of the model interface.
class ModelImpl : public Model, private SolveControl {
  public:
    //! Construct a model.
    //!
    //! The bases and the program passed to clasp are taken from the given
    //! view. If the program is converted instead of solved, clasp solves an
    //! empty program and models contain no atoms.
    ModelImpl(BaseView const &base, Clasp::ClaspFacade &clasp) : base_{&base}, clasp_{&clasp} {
        clasp_->ctx.output.add(extend_);
    }
    ~ModelImpl() override { clasp_->ctx.output.remove(extend_); }

    //! Sets the given model returning true if it is not null.
    auto set_model(Clasp::Model const *mdl, bool clear_extend = true) -> bool {
        // NOTE: Extended symbols carry over to the last model.
        if (clear_extend) {
            extend_.clear();
        }
        return (mdl_ = mdl) != nullptr;
    }

    //! Sets the last model returning true if it is not null.
    //!
    //! The model is left alone while the search runs because its callbacks
    //! might use it.
    auto set_last() -> bool {
        if (!clasp_->solved()) {
            return false;
        }
        return (mdl_ = clasp_->summary().sat() && clasp_->summary().model() != nullptr ? clasp_->summary().model()
                                                                                       : nullptr) != nullptr;
    }

    //! Get the underlying clasp facade.
    auto clasp() -> Clasp::ClaspFacade & { return *clasp_; }

  private:
    void do_symbols(SymbolSelectFlags type, SymbolVec &res) const override {
        assert(mdl_ != nullptr);
        if (auto show_a = intersects(type, SymbolSelectFlags::atoms),
            show_s = intersects(type, SymbolSelectFlags::shown);
            show_a || show_s) {
            for (auto const &base : base_->bases().atoms()) {
                for (size_t i = 0, e = show_a ? base.second->size() : base.second->num_shown(); i != e; ++i) {
                    auto [sym, state] = *base.second->nth(i);
                    if (mdl_->isTrue(solver_literal(state.id))) {
                        res.emplace_back(sym);
                    }
                }
            }
        }
        if (auto const *prg = clasp_program();
            prg != nullptr && intersects(type, SymbolSelectFlags::terms | SymbolSelectFlags::shown)) {
            for (auto const &[term, term_id] : base_->term_base()) {
                if (prg->isShowTermTrue(*mdl_, term_id)) {
                    res.emplace_back(*term);
                }
            }
        }
        if (intersects(type, SymbolSelectFlags::theory | SymbolSelectFlags::shown)) {
            auto syms = extend_.symbols();
            res.insert(res.end(), syms.begin(), syms.end());
        }
    }

    [[nodiscard]] auto do_number() const -> uint64_t override {
        assert(mdl_ != nullptr);
        return mdl_->num;
    }

    [[nodiscard]] auto do_type() const -> ModelType override {
        assert(mdl_ != nullptr);
        if (mdl_->type == Clasp::Model::brave) {
            return ModelType::brave_consequences;
        }
        if (mdl_->type == Clasp::Model::cautious) {
            return ModelType::cautious_consequences;
        }
        return ModelType::model;
    }

    [[nodiscard]] auto do_contains(Symbol sym) const -> bool override {
        assert(mdl_ != nullptr);
        if (sym.type() != SymbolType::function) {
            return false;
        }
        auto *base = base_->bases().get_base(std::tuple{sym.name(), sym.args().size(), sym.has_classical_sign()});
        if (base == nullptr) {
            return false;
        }
        auto it = base->find(sym);
        if (!it) {
            return false;
        }
        return mdl_->isTrue(solver_literal(it->value().id));
    }

    void do_extend(SymbolSpan symbols) override { extend_.add(symbols); }

    [[nodiscard]] auto do_is_true(prg_lit_t lit) const -> bool override {
        assert(mdl_ != nullptr);
        return mdl_->isTrue(solver_literal(lit));
    }

    [[nodiscard]] auto do_is_consequence(prg_lit_t lit) const -> ConsequenceType override {
        assert(mdl_ != nullptr);
        auto const *prg = clasp_program();
        if (prg == nullptr) {
            return mdl_->isTrue(solver_literal(lit)) ? ConsequenceType::true_ : ConsequenceType::false_;
        }
        switch (Clasp::Asp::isConsequence(*prg, lit, *mdl_)) {
            case Clasp::value_true: {
                return ConsequenceType::true_;
            }
            case Clasp::value_false: {
                return ConsequenceType::false_;
            }
            default: {
                return ConsequenceType::unknown;
            }
        }
    }

    [[nodiscard]] auto do_costs() const -> std::span<prg_sum_t const> override {
        assert(mdl_ != nullptr);
        return mdl_->costs;
    }

    [[nodiscard]] auto do_priorities() const -> std::span<prg_weight_t const> override {
        assert(mdl_ != nullptr);
        return mdl_->priorities;
    }

    [[nodiscard]] auto do_optimality_proven() const -> bool override {
        assert(mdl_ != nullptr);
        return mdl_->opt;
    }

    [[nodiscard]] auto do_thread_id() const -> prg_id_t override {
        assert(mdl_ != nullptr);
        return mdl_->sId;
    }

    [[nodiscard]] auto do_control() -> SolveControl & override { return *this; }

    void do_add_clause(PrgLitSpan lits) override {
        assert(mdl_ != nullptr);
        lits_.clear();
        lits_.reserve(lits.size());
        for (auto const &lit : lits) {
            lits_.emplace_back(solver_literal(lit));
        }
        // NOTE: the clause only applies to the current search (there is no step literal in single-shot mode)
        if (auto step = clasp_->ctx.stepLiteral(); !Clasp::isSentinel(step)) {
            lits_.emplace_back(~step);
        }
        std::ignore = mdl_->ctx->commitClause(lits_);
    }

    [[nodiscard]] auto do_bases() const -> Ground::Bases const & override { return base_->bases(); }

    [[nodiscard]] auto do_term_base() const -> TermBaseMap const & override { return base_->term_base(); }

    [[nodiscard]] auto do_clasp_program() const -> Clasp::Asp::LogicProgram const * override {
        return base_->clasp_program();
    }

    [[nodiscard]] auto do_is_fact(prg_lit_t atom) const -> bool override {
        // NOTE: the search is active while the model is inspected
        auto const *prg = clasp_program();
        return prg != nullptr && atom_is_fact(*prg, nullptr, atom);
    }

    [[nodiscard]] auto do_is_shown(prg_lit_t atom) const -> bool override { return base_->is_shown(atom); }

    [[nodiscard]] auto do_is_projected(prg_lit_t atom) const -> bool override { return base_->is_projected(atom); }

    //! Map the given program literal to its solver literal.
    //!
    //! Atoms of converted programs are false.
    [[nodiscard]] auto solver_literal(std::integral auto lit) const -> Clasp::Literal {
        if (auto const *prg = clasp_program(); prg != nullptr) {
            return Clasp::Asp::solverLiteral(*prg, static_cast<prg_lit_t>(lit));
        }
        return lit < 0 ? Clasp::lit_true : Clasp::lit_false;
    }

    BaseView const *base_;
    Clasp::ClaspFacade *clasp_;
    Clasp::Model const *mdl_ = nullptr;
    std::vector<Clasp::Literal> lits_;
    ModelExtend extend_;
};

//! Convert clasp's solve result into clingo's simplified version.
auto convert(Clasp::SolveResult cres) -> SolveResult {
    auto res = SolveResult::empty;
    if (cres.interrupted()) {
        res |= SolveResult::interrupted;
    }
    if (cres.sat()) {
        res |= SolveResult::satisfiable;
    }
    if (cres.unsat()) {
        res |= SolveResult::unsatisfiable;
    }
    if (cres.exhausted()) {
        res |= SolveResult::exhausted;
    }
    return res;
}

//! An event handler that adapts clingo's event handler to clasp's.
class SolveEventHandlerAdapter : public Clasp::EventHandler {
  public:
    //! Construct a solve event handler adapter.
    //!
    //! @param searching flag cleared once the finish event has been delivered
    //! @param hook optional hook called before the event handler
    SolveEventHandlerAdapter(CallbackLock &lock, std::atomic<bool> &searching, ModelImpl &mdl,
                             Control::USolveEventHandler eh, SSolveHook hook)
        : lock_{&lock}, searching_{&searching}, mdl_{&mdl}, eh_{std::move(eh)}, hook_{std::move(hook)} {}

    //! Intercept and report models.
    auto onModel([[maybe_unused]] Clasp::Solver const &slv, Clasp::Model const &mdl) -> bool override {
        if (eh_ || hook_) {
            auto guard = std::scoped_lock{*lock_};
            mdl_->set_model(&mdl);
            if (hook_) {
                hook_->on_model(*mdl_);
            }
            return !eh_ || eh_->on_model(*mdl_);
        }
        // NOTE: symbols added to a previous model must not carry over
        mdl_->set_model(&mdl);
        return true;
    }
    //! Intercept finish events and pass them on as on_stats and on_finish events.
    //!
    //! The finish event is delivered even if reporting the statistics fails.
    //! Once it has been delivered, the search is no longer active.
    //!
    //! @note Log events only go to the event handler of the shared context.
    void onEvent(Clasp::Event const &event) override {
        using namespace Clasp;
        if (auto const *res = event_cast<ClaspFacade::StepReady>(event); res != nullptr) {
            // NOTE: exceptions must not escape finish events because this can
            // interfere with solver cleanup; the first one is rethrown by
            // onFinalize
            if (eh_ || hook_) {
                try {
                    auto guard = std::scoped_lock{*lock_};
                    try {
                        if (auto *stats = mdl_->clasp().getStats(); stats != nullptr) {
                            if (hook_) {
                                hook_->on_stats(*stats);
                            }
                            if (eh_) {
                                eh_->on_stats(*stats);
                            }
                        }
                    } catch (...) {
                        ptr_ = std::current_exception();
                    }
                    if (eh_) {
                        eh_->on_finish(convert(res->summary->result));
                    }
                } catch (...) {
                    if (!ptr_) {
                        ptr_ = std::current_exception();
                    }
                }
            }
            // NOTE: only cleared after the lock has been released because a
            // new search may disable the lock
            searching_->store(false);
        }
    }

    //! Report lower bounds.
    auto onUnsat([[maybe_unused]] Clasp::Solver const &slv, Clasp::Model const &mdl) -> bool override {
        if (eh_ && mdl.lower.active()) {
            auto lower = mdl.lowerBound();
            bound_.assign(std::begin(lower), std::end(lower));
            auto guard = std::scoped_lock{*lock_};
            eh_->on_unsat(bound_);
        }
        return true;
    }

    //! Report unsatisfiable cores.
    void onCore(Potassco::LitSpan core) {
        if (eh_) {
            auto guard = std::scoped_lock{*lock_};
            eh_->on_core(core);
        }
    }

    //! Called once solving is finished.
    //!
    //! This is used for exception propagation. Unlike on_finish, this is not
    //! called in the solver thread but during SolveHandle::get.
    void onFinalize() {
        if (ptr_) {
            std::rethrow_exception(std::exchange(ptr_, nullptr));
        }
    }

    //! Get the underlying ModelImpl.
    [[nodiscard]] auto model() -> ModelImpl & { return *mdl_; }

    //! Get the underlying lock.
    [[nodiscard]] auto get_lock() const -> CallbackLock & { return *lock_; }

  private:
    CallbackLock *lock_;
    std::atomic<bool> *searching_;
    ModelImpl *mdl_;
    Clasp::SumVec bound_;
    Control::USolveEventHandler eh_;
    SSolveHook hook_;
    std::exception_ptr ptr_;
};

//! A solve handle that does nothing.
//!
//! @note This handle is used if no solver has been set up (for example, in
//! ground-only mode).
class SolveHandleFixed : public SolveHandle {
  private:
    auto do_get() -> SolveResult override { return SolveResult::empty; }
    void do_cancel() override {}
    void do_interrupt() override {}
    void do_resume() override {}
    auto do_model() -> Model * override { return nullptr; }
    auto do_last() -> Model const * override { return nullptr; }
    auto do_core() -> PrgLitSpan override { return {}; }
    auto do_wait([[maybe_unused]] double timeout) -> bool override { return true; }
};

auto convert(SolveMode mode) -> Clasp::SolveMode {
    auto res = Clasp::SolveMode::def;
    if (intersects(mode, SolveMode::yield)) {
        res |= Clasp::SolveMode::yield;
    }
    if (intersects(mode, SolveMode::async)) {
        res |= Clasp::SolveMode::async;
    }
    return res;
}

constexpr int random_signal = 65;
constexpr int kill_signal = 9;
//! The error reported if a search was stopped by a signal or time limit.
constexpr auto signal_error = "solving stopped by signal";

//! Whether a search was stopped by a signal or time limit of an application.
//!
//! The other signals are used to stop searches on request.
auto is_app_signal(int signal) -> bool {
    return signal != 0 && signal != random_signal && signal != kill_signal;
}

//! The state of the solve, ground, or backend handle of a control.
//!
//! A control has at most one such handle. It has to be destroyed (or closed
//! in case of a backend handle) before the control is modified or solved
//! again.
struct HandleState {
    //! Whether a solve, ground, or backend handle exists.
    bool open = false;
    //! Whether the top level of the master solver is intact.
    //!
    //! It is not during a search and after a search that failed or was
    //! interrupted. With several threads, clasp does not leave the top level
    //! of the master solver intact after an error, and it does not report an
    //! error that coincides with an interrupt.
    bool top_level = true;
    //! Whether a signal of the application stopped a search.
    //!
    //! Unlike the other members, this is never reset and applies to all
    //! handles of a control because the application ignores further signals.
    //! Another search could not be stopped.
    bool signaled = false;
};

//! The solve handle implementation.
class SolveHandleImpl : public SolveHandle {
  public:
    //! Construct the handle and start the search.
    //!
    //! @param state the state of the handle, which is closed again by the
    //! destructor
    //! @param simplify simplifies the program after a search that ended normally
    SolveHandleImpl(CallbackLock &lock, std::atomic<bool> &searching, ModelImpl &mdl, SolveMode mode,
                    USolveEventHandler eh, SSolveHook hook, HandleState &state, std::function<void()> simplify)
        : eh_{lock, searching, mdl, std::move(eh), std::move(hook)}, hnd_{mdl.clasp().solve(convert(mode), {}, &eh_)},
          simplify_{std::move(simplify)}, state_{&state}, async_{intersects(mode, SolveMode::async)} {}

    //! Stop the search without finalizing it.
    //!
    //! Errors are dropped because clasp completes stopping the search even if
    //! an exception is thrown. Unlike get() and cancel(), the destructor does
    //! not simplify the program.
    ~SolveHandleImpl() noexcept override {
        try {
            auto guard = unlock_guard{eh_.get_lock()};
            hnd_.cancel();
            if (simplify_) {
                state_->top_level = intact_();
            }
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
        // NOTE: the result might not have been requested
        state_->signaled = state_->signaled || (!hnd_.error() && is_app_signal(hnd_.interrupted()));
        state_->open = false;
    }

    //! Rethrow errors raised while finishing the search.
    //!
    //! This has to be called after the search has finished. Unlike get(), it
    //! does not finalize the search and does not fail if it was interrupted.
    void check() { eh_.onFinalize(); }

  private:
    auto do_get() -> SolveResult override {
        auto guard = unlock_guard{eh_.get_lock()};
        auto res = hnd_.get();
        // NOTE: in yield mode, the search might only be paused at a model
        if (!hnd_.running()) {
            simplify_once_();
        }
        if (res.interrupted() && is_app_signal(res.signal)) {
            // NOTE: errors raised while finishing the search take precedence
            eh_.onFinalize();
            state_->signaled = true;
            throw std::runtime_error(signal_error);
        }
        if (res.unsat()) {
            eh_.onCore(unsat_core());
        }
        eh_.onFinalize();
        return convert(res);
    }
    void do_cancel() override {
        auto guard = unlock_guard{eh_.get_lock()};
        hnd_.cancel();
        simplify_once_();
    }
    //! Whether the stopped search ended without an error or interrupt.
    [[nodiscard]] auto intact_() const -> bool { return !hnd_.error() && hnd_.interrupted() == 0; }
    //! Simplify the program once after the search has stopped.
    //!
    //! Only searches that ended normally are used for simplification.
    void simplify_once_() {
        if (auto simplify = std::exchange(simplify_, nullptr); simplify) {
            state_->top_level = intact_();
            if (state_->top_level) {
                simplify();
            }
        }
    }
    void do_interrupt() override { static_cast<void>(hnd_.interrupt()); }
    void do_resume() override {
        auto guard = unlock_guard{eh_.get_lock()};
        hnd_.resume();
    }
    auto do_model() -> Model * override {
        auto guard = unlock_guard{eh_.get_lock()};
        return eh_.model().set_model(hnd_.model(), false) ? &eh_.model() : nullptr;
    }
    auto do_last() -> Model const * override {
        // NOTE: clasp marks the search as stopped only after the summary is complete
        return !hnd_.running() && eh_.model().set_last() ? &eh_.model() : nullptr;
    }
    auto do_core() -> PrgLitSpan override {
        // NOTE: getting the core waits for the search
        auto guard = unlock_guard{eh_.get_lock()};
        return unsat_core();
    }
    //! Get the core assuming that the caller released the lock.
    auto unsat_core() -> PrgLitSpan {
        auto const &clasp = eh_.model().clasp();
        core_.clear();
        if (auto core = clasp.summary().unsatCore(); !core.empty()) {
            clasp.asp()->translateCore(core, core_);
        }
        return core_;
    }
    auto do_wait(double timeout) -> bool override {
        auto guard = unlock_guard{eh_.get_lock()};
        // NOTE: without a search thread, the search only advances in the
        // calling thread and the timeout does not apply
        if (timeout < 0 || !async_) {
            return hnd_.wait(), true;
        }
        if (timeout == 0) {
            return hnd_.ready();
        }
        return hnd_.waitFor(timeout);
    }

    SolveEventHandlerAdapter eh_;
    Clasp::ClaspFacade::SolveHandle hnd_;
    std::function<void()> simplify_;
    Potassco::LitVec mutable core_;
    HandleState *state_;
    bool async_;
};

//! Forward the warnings of clasp to the logger.
//!
//! The handler is only installed if clasp has no event handler yet; the clingo
//! application, for example, prints clasp's warnings itself.
//!
//! Warnings are reported in lock-step with the other callbacks. Without an
//! active search, there are no solver threads, so warnings come from the
//! caller inside a function of the controller and are passed on directly. During a
//! search, they can come from any thread, including one holding the callback
//! lock, so waiting for it could deadlock. If the lock is taken and the logger
//! has an output function, the warning is printed to stderr instead, still
//! subject to the filters and limit of the logger. A logger without an output
//! function calls no user code and is used directly.
class WarningHandler : public Clasp::EventHandler {
  public:
    WarningHandler(CallbackLock &lock, std::atomic<bool> const &searching, Logger &log)
        : lock_{&lock}, searching_{&searching}, log_{&log} {}
    WarningHandler(WarningHandler const &other) = delete;
    WarningHandler(WarningHandler &&other) = delete;
    auto operator=(WarningHandler const &other) -> WarningHandler & = delete;
    auto operator=(WarningHandler &&other) -> WarningHandler & = delete;
    ~WarningHandler() override {
        if (ctx_ != nullptr && ctx_->eventHandler() == this) {
            ctx_->setEventHandler(nullptr);
        }
    }

    //! Install the handler if the given context has no handler yet.
    void install(Clasp::SharedContext &ctx) {
        if (ctx.eventHandler() == nullptr) {
            ctx.setEventHandler(this);
            ctx_ = &ctx;
        }
    }

    void onEvent(Clasp::Event const &event) override {
        auto const *log = Clasp::event_cast<Clasp::LogEvent>(event);
        if (log == nullptr || !log->isWarning()) {
            return;
        }
        if (!searching_->load()) {
            print_(log->msg);
            return;
        }
        // NOTE: without an output function, the logger does not call user code
        if (auto callback = std::unique_lock{*lock_, std::try_to_lock}; callback.owns_lock() || !log_->has_output()) {
            print_(log->msg);
            return;
        }
        if (log_->check(MessageCode::warn)) {
            auto msg = Logger::format(Message{MessageCode::warn, log->msg, nullptr, {}}, log_->color());
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
            fprintf(stderr, "%s\n", msg.c_str());
            fflush(stderr);
        }
    }

  private:
    //! Pass the warning to the logger.
    void print_(char const *msg) {
        if (log_->check(MessageCode::warn)) {
            log_->print(MessageCode::warn, msg);
        }
    }

    CallbackLock *lock_;
    std::atomic<bool> const *searching_;
    Logger *log_;
    Clasp::SharedContext *ctx_ = nullptr;
};

//! A propagator calling the callbacks of another one while holding the
//! callback lock.
//!
//! In lock-step mode, this serializes the callbacks of all propagators with
//! each other and with the event handlers of the search. Outside of searches,
//! callbacks are only called by the clingo call of the caller, for example,
//! undo when the next step begins after a search was aborted by an exception.
//! The caller might hold the lock then, so it is not taken.
class LockedPropagator : public Propagator {
  public:
    LockedPropagator(CallbackLock &lock, std::atomic<bool> const &searching, UPropagator prop)
        : lock_{&lock}, searching_{&searching}, prop_{std::move(prop)} {}

    [[nodiscard]] auto hasHeuristic() const -> bool override { return prop_->hasHeuristic(); }

    void init(Potassco::AbstractAssignment const &assignment, Init &init) override {
        call_([&] { prop_->init(assignment, init); });
    }
    void attach(Potassco::AbstractAssignment const &assignment, Control &ctrl) override {
        call_([&] { prop_->attach(assignment, ctrl); });
    }
    void propagate(Potassco::AbstractAssignment const &assignment, Control &ctrl, Potassco::LitSpan changes) override {
        call_([&] { prop_->propagate(assignment, ctrl, changes); });
    }
    void check(Potassco::AbstractAssignment const &assignment, Control &ctrl) override {
        call_([&] { prop_->check(assignment, ctrl); });
    }
    void undo(Potassco::AbstractAssignment const &assignment, Potassco::LitSpan undo) override {
        call_([&] { prop_->undo(assignment, undo); });
    }
    auto decide(Potassco::AbstractAssignment const &assignment, Potassco::Lit_t fallback) -> Potassco::Lit_t override {
        return call_([&] { return prop_->decide(assignment, fallback); });
    }

  private:
    //! Call the given function holding the lock during searches.
    template <class F> auto call_(F const &fun) -> std::invoke_result_t<F const &> {
        if (!searching_->load()) {
            return fun();
        }
        auto guard = std::scoped_lock{*lock_};
        return fun();
    }

    CallbackLock *lock_;
    std::atomic<bool> const *searching_;
    UPropagator prop_;
};

//! Check whether the given rule is a fact.
auto is_fact_rule(PrgLitSpan head, PrgLitSpan body, bool choice) -> bool {
    return !choice && head.size() == 1 && body.empty();
}

//! Integrate facts and inform the grounder about updated domains.
//!
//! An added atom is a fact if clasp's program says so or if it is among the
//! given facts, which are the heads of rules with empty bodies. The latter
//! are needed if the program is not passed to clasp.
void end_ground_(std::vector<std::pair<prg_lit_t, SharedSymbol>> &added, std::vector<prg_lit_t> &facts,
                 Clasp::Asp::LogicProgram &prg, Grounder &grd) {
    std::ranges::sort(facts);
    for (auto const &[lit, sym] : added) {
        assert(lit > 0);
        auto sig = sym->signature();
        assert(sig.has_value());
        grd.mark_sig(*sig);
        if (prg.isFact(lit) || std::ranges::binary_search(facts, lit)) {
            auto *base = grd.base().get_base(*sig);
            assert(base != nullptr);
            auto it = base->find(*sym);
            assert(it.has_value() && it->value().state != Ground::StateAtom::unknown);
            it->value().state = Ground::StateAtom::fact;
        }
    }
    std::ignore = grd.ground({});
}

class BackendHandleImpl : public BackendHandle {
  public:
    //! Construct the handle and mark the given state as open until the handle
    //! is closed or destroyed.
    BackendHandleImpl(HandleState &state, Grounder &grounder, ProgramBackend &backend, Clasp::Asp::LogicProgram &prg,
                      Output::TheoryData &theory)
        : state_{&state}, grd_{&grounder}, backend_{&backend}, prg_{&prg}, theory_{&theory} {
        // NOTE: the program is frozen for good once it is unsatisfiable
        if (prg.frozen()) {
            discarded_ = static_cast<prg_lit_t>(prg.endAtom());
        }
        state.open = true;
    }

    BackendHandleImpl(BackendHandleImpl const &) = delete;
    BackendHandleImpl(BackendHandleImpl &&) = delete;
    auto operator=(BackendHandleImpl const &) -> BackendHandleImpl & = delete;
    auto operator=(BackendHandleImpl &&) -> BackendHandleImpl & = delete;

    ~BackendHandleImpl() override { release_(); }

  private:
    auto do_backend() -> ProgramBackend * override {
        check_open_();
        return discarded_ == 0 ? backend_ : nullptr;
    }

    auto do_theory() -> Output::TheoryData & override {
        check_open_();
        return *theory_;
    }

    auto do_store() -> SymbolStore & override {
        check_open_();
        return grd_->store();
    }

    auto do_new_atom() -> prg_lit_t override {
        check_open_();
        return discarded_ == 0 ? backend_->next_lit() : discarded_++;
    }

    auto do_add_atom(Symbol atom) -> prg_lit_t override {
        check_open_();
        if (auto sig = atom.signature(); sig) {
            if (discarded_ != 0) {
                auto *base = grd_->base().get_base(*sig);
                auto it = base != nullptr ? base->find(atom) : std::nullopt;
                return it.has_value() ? static_cast<prg_lit_t>(it->value().id) : discarded_++;
            }
            auto lock = GCLock{store()};
            auto &base = grd_->base().add_base(*sig);
            auto ret =
                base.add(atom, Ground::StateAtom::derived, [this] { return static_cast<size_t>(backend_->next_lit()); })
                    .first;
            auto lit = static_cast<prg_lit_t>(ret.value().id);
            if (ret.value().state != Ground::StateAtom::fact) {
                added_.emplace_back(lit, ret.key());
            }
            return lit;
        }
        throw std::runtime_error("invalid atom");
    }

    void do_rule(PrgLitSpan head, PrgLitSpan body, bool choice) override {
        check_open_();
        if (discarded_ == 0) {
            backend_->rule(head, body, choice);
            if (is_fact_rule(head, body, choice)) {
                facts_.emplace_back(head.front());
            }
        }
    }

    void do_close() override {
        if (auto *grd = std::exchange(grd_, nullptr); grd != nullptr) {
            // NOTE: the handle is closed even if finalizing fails
            POTASSCO_SCOPE_EXIT({ release_(); });
            end_ground_(added_, facts_, *prg_, *grd);
            backend_->end_ground();
        }
    }

    void release_() noexcept {
        if (state_ != nullptr) {
            std::exchange(state_, nullptr)->open = false;
        }
    }

    void check_open_() const {
        if (grd_ == nullptr) {
            throw std::logic_error("backend is closed");
        }
    }

    HandleState *state_;
    Grounder *grd_;
    ProgramBackend *backend_;
    Clasp::Asp::LogicProgram *prg_;
    Output::TheoryData *theory_;
    std::vector<std::pair<prg_lit_t, SharedSymbol>> added_;
    std::vector<prg_lit_t> facts_;
    //! The next unused literal if changes are discarded and zero otherwise.
    prg_lit_t discarded_ = 0;
};

} // namespace

//! The data members of the controller.
struct Controller::Impl : BaseView {
    //! States for step transitions.
    //!
    //! The initial state is special and is only entered initially. The
    //! grounded and solved states are entered after grounding and solving,
    //! respectively.
    enum class State : uint8_t {
        initial,  //< initial step
        grounded, //< step has been grounded
        solved,   //< step has been solved
    };

    class AspifBackend;

    Impl(Clasp::ClaspFacade &clasp, Clasp::Cli::ClaspCliConfig &clasp_config, Logger &log, SymbolStore &store,
         Scripts &scripts, ControllerOptions opts, bool incremental, FILE *out)
        : warnings_{lock_, searching_, log}, clasp_{start_(clasp, clasp_config, opts.mode, incremental)},
          config_{clasp_config}, stream_{out}, opts_{std::move(opts)},
          out_{make_output_(store, opts_.mode, opts_.backend_type, opts_.reify_flags)},
          grd_{log, store, opts_.ropts, opts_.gopts, *out_}, scripts_{&scripts} {}

    //! Create output according to mode.
    //!
    //! This function additionally initializes required members, for example,
    //! the backend for the clasp output.
    //!
    //! @param mode the configured output mode
    //! @param backend_type the configured backend type to use when in solving mode
    //! @param reify_flags the flag defining options for the reification backend
    //! @return the resulting output
    auto make_output_(SymbolStore &store, AppMode mode, BackendType backend_type, ReifyFlags reify_flags) -> UOutputStm;

    //! Start clasp in solving mode after installing the warning handler.
    //!
    //! Clasp already warns while it is started.
    auto start_(Clasp::ClaspFacade &clasp, Clasp::Cli::ClaspCliConfig &clasp_config, AppMode mode, bool incremental)
        -> Clasp::ClaspFacade * {
        warnings_.install(clasp.ctx);
        if (mode == AppMode::solve) {
            clasp.startAsp(clasp_config, incremental);
        }
        return &clasp;
    }

    //! Throw if a solve, ground, or backend handle exists.
    //!
    //! This includes the time of an active search or grounding, also from
    //! inside its callbacks.
    void check_no_handle_() const {
        if (handle_.open) {
            throw std::logic_error("cannot modify or solve the program while a handle is open");
        }
    }

    //! Throw if a handle exists or a single-shot program has been solved.
    void check_idle_() const {
        check_no_handle_();
        // NOTE: clasp releases or freezes a single-shot program for its only
        // search, and nothing leaves the solved state afterward
        if (opts_.single_shot && opts_.mode == AppMode::solve && state_ == State::solved) {
            throw std::logic_error("cannot modify or solve a single-shot program after solving");
        }
    }

    //! Prepare the controller for grounding.
    void prepare_();

    //! Simplify the grounder's domain with the solvers assignment.
    void simplify_();

    //! Ground and solve incrementally.
    void incmode_(Controller &controller);

    //! Get the hook to use for solving.
    //!
    //! Returns null if the program is not solved. This includes convert modes,
    //! in which clasp only solves an empty stand-in program.
    [[nodiscard]] auto active_hook_() const -> SSolveHook {
        return opts_.mode == AppMode::solve && opts_.backend_type == BackendType::clasp ? hook_ : nullptr;
    }

    //! Whether the current exception reports that a signal stopped a search.
    //!
    //! The exception might have been passed through the C API, which preserves
    //! only its message.
    [[nodiscard]] auto stopped_by_signal_() const -> bool {
        if (handle_.signaled) {
            try {
                throw;
            } catch (std::exception const &e) {
                return std::string_view{e.what()} == signal_error;
            } catch (...) {
                return false;
            }
        }
        return false;
    }

    //! Prepare the hook for solving.
    void prepare_hook_() {
        if (auto hook = active_hook_(); hook) {
            preparing_ = true;
            try {
                hook->prepare();
            } catch (...) {
                preparing_ = false;
                throw;
            }
            preparing_ = false;
            // NOTE: the hook can modify the program
            check_idle_();
            grd_.check_usable();
        }
    }

    [[nodiscard]] auto do_bases() const -> Ground::Bases const & override { return grd_.base(); }

    [[nodiscard]] auto do_term_base() const -> TermBaseMap const & override { return terms_; }

    // NOTE: in convert modes, clasp only solves an empty stand-in program,
    // whose atoms are unrelated to the converted ones
    [[nodiscard]] auto do_clasp_program() const -> Clasp::Asp::LogicProgram const * override {
        return opts_.mode == AppMode::solve && opts_.backend_type == BackendType::clasp ? clasp_->asp() : nullptr;
    }

    [[nodiscard]] auto do_is_fact(prg_lit_t atom) const -> bool override {
        auto const *prg = clasp_program();
        if (prg == nullptr) {
            return false;
        }
        // NOTE: the solver must not be inspected while it is searching or if
        // a search left it broken
        auto use_solver = handle_.top_level && clasp_->ctx.ok();
        return atom_is_fact(*prg, use_solver ? clasp_->ctx.master() : nullptr, atom);
    }

    [[nodiscard]] auto do_is_shown(prg_lit_t atom) const -> bool override {
        return clasp_program() != nullptr && outputs_.is_shown(atom);
    }

    [[nodiscard]] auto do_is_projected(prg_lit_t atom) const -> bool override {
        return clasp_program() != nullptr && outputs_.is_projected(atom);
    }

    CallbackLock lock_;
    //! Whether a search has been started and not yet delivered its finish
    //! event.
    std::atomic<bool> searching_ = false;
    WarningHandler warnings_;
    std::vector<UPropagator> propagators_;
    TermBaseMap terms_;
    OutputAtoms outputs_;
    Clasp::ClaspFacade *clasp_;
    ClingoConfig config_;
    Util::OutputStream stream_;
    UProgramBackend backend_;
    std::unique_ptr<Output::TheoryData> theory_;
    std::unique_ptr<Potassco::AbstractProgram> output_program_;
    std::unique_ptr<Potassco::AbstractProgram> program_;
    ControllerOptions opts_;
    UOutputStm out_;
    UModel mdl_;
    Grounder grd_;
    Scripts *scripts_;
    State state_ = State::initial;
    BuiltinIncludes includes_ = BuiltinIncludes::empty;
    void *data_ = nullptr;
    HandleState handle_;
    //! The hook for solve calls while running the main function.
    SSolveHook hook_;
    //! Whether the hook is being prepared.
    bool preparing_ = false;
    bool block_main_ = false;
};

//! Implementation of the program backend used during aspif parsing.
//!
//! Some of the functions here directly dispatch to the backend and some others
//! into the data structures of the controller. In the latter case, data is
//! passed to the underlying backend later.
class Controller::Impl::AspifBackend : public ProgramBackend, public TheoryBackend {
  public:
    explicit AspifBackend(Controller &controller) : controller_{&controller} {}

    //! Pass the assumptions of the last step to the backend.
    void end_parse() {
        if (!assumptions_.empty()) {
            controller_->impl_->backend_->assume(assumptions_);
        }
    }

  private:
    //! Prepare the program to add aspif statements.
    void do_preamble([[maybe_unused]] unsigned major, [[maybe_unused]] unsigned minor,
                     [[maybe_unused]] unsigned revision, bool incremental) override {
        if (incremental) {
            controller_->enable_updates();
        }
        // this is going to call preamble in the underlying backend
        controller_->impl_->prepare_();
    }

    void do_begin_step() override {
        // NOTE: We do not call begin step on the underlying backend here. This
        // is handled by prepare above.

        // Steps are merged and solved once after parsing, so only the
        // assumptions of the last step apply. They are collected here and
        // passed to the backend in end_parse. This means that the step counter
        // won't be incremented for incremental aspif programs.
        assumptions_.clear();

        // We clear the theory and element term mappings here to incrementally
        // update the underlying theory data. During normal processing, the
        // theory data will be empty at this point. However, when reading
        // multi-shot aspif programs, theory data from multiple steps will be
        // merged. Clearing the mapping tables ensures that there are no
        // redefinition errors when the same term or element ids are reused in
        // different steps.
        term_map_.clear();
        elem_map_.clear();
    }

    void do_end_step() override {
        // NOTE: We integrate facts here but do not call end step. The program
        // parts in aspif files are thus merged and later solve calls introduce
        // the actual steps.
        end_ground_(added_, facts_, *controller_->impl_->clasp_->asp(), controller_->impl_->grd_);
        added_.clear();
        facts_.clear();
    }

    //! Show the atom with the given symbol and literal.
    //!
    //! Shown atoms are not passed through to the backend here. Instead, they
    //! are added to the grounder's domain in a similar way as the backend
    //! does. However, for the aspif reader, we check that the atom has indeed
    //! just been added and received the same literal as the one given in the
    //! aspif output.
    void do_show_atom(Symbol sym, prg_lit_t lit) override {
        auto sig = sym.signature();
        if (!sig) {
            throw std::runtime_error{"unexpected symbol for atom in aspif file"};
        }
        // NOTE: the grounder marks the bases, which must not change during a
        // collection
        auto lock = GCLock{controller_->impl_->grd_.store()};
        auto &base = controller_->impl_->grd_.base().add_base(*sig);
        auto it = base.add(sym, Ground::StateAtom::derived, [lit] { return lit; }).first;
        if (std::cmp_not_equal(it->second.id, lit)) {
            throw std::runtime_error{"redefinition of atom in aspif file"};
        }
        added_.emplace_back(lit, sym);
    }

    void do_end_ground() override { controller_->impl_->backend_->end_ground(); }

    auto do_next_lit() -> prg_lit_t override { return controller_->impl_->backend_->next_lit(); }
    auto do_fact_lit() -> std::optional<prg_lit_t> override { return controller_->impl_->backend_->fact_lit(); }

    void do_rule(PrgLitSpan head, PrgLitSpan body, bool choice) override {
        controller_->impl_->backend_->rule(head, body, choice);
        if (is_fact_rule(head, body, choice)) {
            facts_.emplace_back(head.front());
        }
    }
    void do_bd_aggr(PrgLitSpan head, WeightedPrgLitSpan body, int32_t bound, bool choice) override {
        controller_->impl_->backend_->bd_aggr(head, body, bound, choice);
    }
    void do_show_term(Symbol sym, PrgLitSpan body) override { controller_->impl_->backend_->show_term(sym, body); }
    void do_show_term(Symbol sym, prg_id_t id) override { controller_->impl_->backend_->show_term(sym, id); }
    void do_show_term(prg_id_t id, PrgLitSpan body) override { controller_->impl_->backend_->show_term(id, body); }
    void do_edge(prg_id_t u, prg_id_t v, PrgLitSpan body) override { controller_->impl_->backend_->edge(u, v, body); }
    void do_heuristic(prg_lit_t atom, prg_weight_t weight, prg_weight_t prio, HeuristicType type,
                      PrgLitSpan body) override {
        controller_->impl_->backend_->heuristic(atom, weight, prio, type, body);
    }
    void do_external(prg_lit_t atom, ExternalType type) override { controller_->impl_->backend_->external(atom, type); }
    void do_project(PrgLitSpan atoms) override { controller_->impl_->backend_->project(atoms); }
    void do_assume(PrgLitSpan literals) override {
        assumptions_.insert(assumptions_.end(), literals.begin(), literals.end());
    }
    void do_minimize(prg_weight_t priority, WeightedPrgLitSpan body) override {
        controller_->impl_->backend_->minimize(priority, body);
    }

    //! Get a remapped term.
    auto term_(prg_id_t id) -> prg_id_t {
        if (auto it = term_map_.find(id); it != term_map_.end()) {
            return it->second;
        }
        throw std::runtime_error{"unknown term id"};
    }

    //! Get the remapped terms.
    auto term_(PrgIdSpan span) {
        Output::TheoryData::IdVec vec;
        vec.reserve(span.size());
        std::ranges::transform(span, std::back_inserter(vec), [this](auto id) { return term_(id); });
        return vec;
    }

    //! Remap the old term to the new one.
    void term_(prg_id_t id_old, prg_id_t id_new) { term_map_[id_old] = id_new; }

    //! Get the remapped element.
    auto elem_(prg_id_t id) -> prg_id_t {
        if (auto it = elem_map_.find(id); it != elem_map_.end()) {
            return it->second;
        }
        throw std::runtime_error{"unknown element id"};
    }

    //! Get the remapped elements.
    auto elem_(PrgIdSpan span) {
        Output::TheoryData::IdVec vec;
        vec.reserve(span.size());
        std::ranges::transform(span, std::back_inserter(vec), [this](auto id) { return elem_(id); });
        return vec;
    }

    //! Remap the old elem to the new one.
    void elem_(prg_id_t id_old, prg_id_t id_new) { elem_map_[id_old] = id_new; }

    void do_num(prg_id_t id, int32_t num) override { term_(id, data_->num(num)); }

    void do_str(prg_id_t id, std::string_view str) override { term_(id, data_->str(*store_->string(str))); }

    void do_fun(prg_id_t id, prg_id_t name, PrgIdSpan args) override {
        term_(id, data_->fun(term_(name), term_(args)));
    }

    void do_tup(prg_id_t id, TheoryTermTupleType type, PrgIdSpan args) override {
        term_(id, data_->tup(type, term_(args)));
    }

    void do_elem(prg_id_t id, PrgIdSpan terms, PrgLitSpan cond) override { elem_(id, data_->elem(term_(terms), cond)); }

    void do_atom(prg_lit_t lit_or_zero, prg_id_t name, PrgIdSpan elems,
                 std::optional<std::pair<prg_id_t, prg_id_t>> guard) override {
        auto lit = [lit_or_zero] { return lit_or_zero; };
        if (guard) {
            data_->atom(lit, term_(name), elem_(elems), std::pair{term_(guard->first), term_(guard->second)});
        } else {
            data_->atom(lit, term_(name), elem_(elems), std::nullopt);
        }
    }

    Controller *controller_;
    SymbolStore *store_{&controller_->impl_->grd_.store()};
    Output::TheoryData *data_{controller_->impl_->theory_.get()};
    std::vector<std::pair<prg_lit_t, SharedSymbol>> added_;
    std::vector<prg_lit_t> facts_;
    Util::unordered_map<prg_id_t, prg_id_t> term_map_;
    Util::unordered_map<prg_id_t, prg_id_t> elem_map_;
    PrgLitVec assumptions_;
};

void Scripts::register_script(std::string_view name, UScript script) {
    if (std::ranges::find(scripts_, name, &ScriptVec::value_type::first) != scripts_.end()) {
        throw std::invalid_argument("script already registered: " + std::string{name});
    }
    scripts_.emplace_back(name, std::move(script));
}

void Scripts::do_exec(Location const &loc, Logger &log, std::string_view name, std::string_view code) {
    auto it = std::ranges::find(scripts_, name, &ScriptVec::value_type::first);
    if (it == scripts_.end()) {
        CLINGO_REPORT_LOC(log, error, loc) << "script support for '" << name << "' not available";
        throw std::runtime_error("script support not available");
    }
    it->second->exec(code);
}

auto Scripts::find_(std::string_view name, size_t args) -> Script * {
    auto *ret = static_cast<Script *>(nullptr);
    for (auto const &script : scripts_) {
        if (script.second->callable(name, args)) {
            if (ret != nullptr) {
                throw std::runtime_error("function `" + std::string{name} + "/" + std::to_string(args) +
                                         "` defined by more than one script");
            }
            ret = script.second.get();
        }
    }
    return ret;
}

void Scripts::main(Controller &controller) {
    if (auto *script = find_("main", 0); script != nullptr) {
        script->main(controller);
    }
}

auto Scripts::do_callable(std::string_view name, size_t args) -> bool {
    return find_(name, args) != nullptr;
}

void Scripts::do_call(Location const &loc, std::string_view name, SymbolSpan args, SymbolVec &out) {
    out.clear();
    if (auto *script = find_(name, args.size()); script != nullptr) {
        script->call(loc, name, args, out);
    }
}

Controller::Controller(Clasp::ClaspFacade &clasp, Clasp::Cli::ClaspCliConfig &clasp_config, Logger &log,
                       SymbolStore &store, Scripts &scripts, ControllerOptions opts, bool incremental, FILE *out)
    : impl_{std::make_unique<Impl>(clasp, clasp_config, log, store, scripts, std::move(opts), incremental, out)} {
}

Controller::~Controller() = default;

auto Controller::Impl::make_output_(SymbolStore &store, AppMode mode, BackendType backend_type, ReifyFlags reify_flags)
    -> UOutputStm {
    if (mode != AppMode::solve) {
        return Output::make_text_output(stream_.buffer());
    }

    switch (backend_type) {
        case BackendType::clasp: {
            program_ = std::make_unique<Clasp::Asp::LogicProgramAdapter>(*clasp_->asp());
            break;
        }
        case BackendType::aspif: {
            program_ = std::make_unique<Potassco::AspifOutput>(stream_);
            break;
        }
        case BackendType::smodels: {
            output_program_ = std::make_unique<Potassco::SmodelsOutput>(stream_, true, clasp_->asp()->falseAtom());
            program_ = std::make_unique<Potassco::SmodelsConvert>(*output_program_, true);
            break;
        }
        case BackendType::reify: {
            Potassco::Reifier::Options reify_opts{};
            reify_opts.reifyStep = Potassco::test(reify_flags, ReifyFlags::reify_step);
            reify_opts.calculateSccs = Potassco::test(reify_flags, ReifyFlags::reify_scc);
            program_ = std::make_unique<Potassco::Reifier>(stream_, reify_opts);
            break;
        }
    }
    POTASSCO_ASSERT(program_, "invalid backend type");

    std::unique_ptr<AbstractProgramBackendImpl> backend;
    if (backend_type == BackendType::clasp) {
        backend = std::make_unique<ProgramBackendImpl>(*program_, *clasp_->asp(), terms_, outputs_);
    } else {
        backend = std::make_unique<PotasscoBackend>(*program_, terms_);
    }

    theory_ = std::make_unique<Output::TheoryData>(store, *backend);
    backend_ = std::move(backend);

    return Output::make_backend_output(store, *backend_, *theory_);
}

void Controller::interrupt() noexcept {
    try {
        clasp_facade().interrupt(random_signal);
    } catch (std::exception const &e) {
        fprintf(stderr, "panic: %s\n", e.what());
        std::terminate();
    }
}

void Controller::main(std::span<std::string_view const> const &files) {
    parse(files);
    main();
}

void Controller::Impl::incmode_(Controller &controller) {
    auto &store = grd_.store();
    auto part_check = store.string("check");
    auto part_step = store.string("step");
    auto part_base = store.string("base");

    controller.parse(std::string{"#program check(t).\n#external "} + opts_.iquery +
                     "(t). [true]\n"
                     "#program step(t).\n"
                     "#external " +
                     opts_.iquery + "(t-1). [release]\n");

    size_t step = 0;
    auto ret = SolveResult::empty;
    auto cont = [&] {
        if (opts_.imax && step >= *opts_.imax) {
            return false;
        }
        if (step == 0 || step < opts_.imin) {
            return true;
        }
        if (opts_.istop == IStop::sat && intersects(ret, SolveResult::satisfiable)) {
            return false;
        }
        if (opts_.istop == IStop::unsat && intersects(ret, SolveResult::unsatisfiable)) {
            return false;
        }
        if (opts_.istop == IStop::unknown && !intersects(ret, SolveResult::satisfiable | SolveResult::unsatisfiable)) {
            return false;
        }
        return true;
    };
    while (cont()) {
        using Param = CppClingo::Input::ProgramParam;
        CppClingo::Input::ProgramParamVec parts;
        auto num = CppClingo::SymbolStore::num(Util::safe_cast<int32_t>(step));
        parts.emplace_back(Param{part_check, {num}});
        if (step > 0) {
            parts.emplace_back(Param{part_step, {num}});
        } else {
            parts.emplace_back(Param{part_base, {}});
        }
        controller.ground(parts, nullptr);
        if (opts_.mode == AppMode::solve) {
            ret = controller.solve()->get();
        }
        step += 1;
    }
}

void Controller::enable_updates() {
    if (impl_->opts_.mode == AppMode::solve) {
        if (impl_->opts_.single_shot) {
            impl_->clasp_->keepProgram();
        } else if (!impl_->clasp_->incremental()) {
            impl_->clasp_->enableProgramUpdates();
        }
    }
}

void Controller::keep_program() {
    if (impl_->opts_.mode == AppMode::solve) {
        impl_->clasp_->keepProgram();
    }
}

void Controller::main(SSolveHook hook) {
    impl_->check_no_handle_();
    if (hook && impl_->hook_ && !hook->equal(*impl_->hook_)) {
        throw std::logic_error("main is already running with a different solve hook");
    }
    // NOTE: nested calls without a hook keep the current one
    class HookGuard {
      public:
        HookGuard(SSolveHook &target, SSolveHook hook)
            : target_{&target}, prev_{hook ? std::exchange(target, std::move(hook)) : target} {}
        HookGuard(HookGuard &&other) = delete;
        ~HookGuard() { *target_ = std::move(prev_); }

      private:
        SSolveHook *target_;
        SSolveHook prev_;
    } guard{impl_->hook_, std::move(hook)};
    if (!impl_->block_main_ && impl_->scripts_->callable("main", 0)) {
        enable_updates();
        impl_->scripts_->main(*this);
    } else {
        if (impl_->opts_.mode == AppMode::parse) {
            output_unprocessed_program(impl_->stream_);
            return;
        }
        if (impl_->opts_.mode == AppMode::rewrite) {
            output_program(impl_->stream_);
            return;
        }
        bool inc = intersects(impl_->includes_, BuiltinIncludes::incmode);
        // NOTE: a hook can solve multiple times
        auto hook = impl_->active_hook_();
        if (impl_->opts_.mode == AppMode::solve && (inc || hook)) {
            enable_updates();
        }
        try {
            if (inc) {
                impl_->incmode_(*this);
            } else {
                auto const &parts = impl_->grd_.get_parts();
                ground(parts ? parts->elems() : Input::ProgramParamVec{{impl_->grd_.store().string("base"), {}}},
                       nullptr);
                if (impl_->opts_.mode == AppMode::solve && (!hook || !hook->solve())) {
                    auto hnd = solve(nullptr);
                    if (auto *impl = dynamic_cast<SolveHandleImpl *>(hnd.get()); impl != nullptr) {
                        impl->check();
                    }
                }
            }
        } catch (...) {
            // NOTE: the application reports the signal
            if (!impl_->stopped_by_signal_()) {
                throw;
            }
        }
    }
}

auto Controller::map_model(Clasp::Model const &mdl) -> Model & {
    assert(impl_->mdl_);
    // NOLINTNEXTLINE
    static_cast<ModelImpl &>(*impl_->mdl_).set_model(&mdl, false);
    return *impl_->mdl_;
}

auto Controller::solve(USolveEventHandler handler, PrgLitSpan assumptions, SolveMode mode) -> USolveHandle {
    // NOTE: solver threads of an active search may wait for the lock
    impl_->check_idle_();
    if (impl_->preparing_) {
        throw std::logic_error("cannot solve while preparing to solve");
    }
    if (impl_->handle_.signaled) {
        throw std::runtime_error(signal_error);
    }
    impl_->grd_.check_usable();
    if (impl_->state_ == Impl::State::initial ||
        (impl_->state_ == Impl::State::solved && impl_->opts_.backend_type != BackendType::clasp)) {
        // we inject an empty ground to go to grounded state
        ground(Input::ProgramParamVec{}, nullptr);
    }
    impl_->prepare_hook_();
    impl_->lock_.enable(intersects(mode, SolveMode::lock));
    auto guard = unlock_guard{impl_->lock_};
    auto prev_state = std::exchange(impl_->state_, Impl::State::solved);
    if (impl_->opts_.mode == AppMode::solve) {
        if (prev_state != Impl::State::solved) {
            if (!assumptions.empty()) {
                impl_->backend_->assume(assumptions);
            }
            impl_->backend_->end_step();
        } else {
            // we keep the current program and only update solving-related state
            impl_->clasp_->update(Clasp::ClaspFacade::update_solve);
            if (!assumptions.empty()) {
                impl_->backend_->assume(assumptions);
            }
        }
        bool prepared = impl_->clasp_->prepare();
        impl_->theory_->reset();
        buf().flush();

        if (prepared) {
            if (impl_->mdl_ == nullptr) {
                impl_->mdl_ = std::make_unique<ModelImpl>(*impl_, *impl_->clasp_);
            } else {
                // NOLINTNEXTLINE
                static_cast<ModelImpl *>(impl_->mdl_.get())->set_model(nullptr);
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
            auto &mdl = static_cast<ModelImpl &>(*impl_->mdl_);
            // NOTE: the search may finish before the handle is constructed
            impl_->searching_ = true;
            impl_->handle_.open = true;
            impl_->handle_.top_level = false;
            try {
                return std::make_unique<SolveHandleImpl>(impl_->lock_, impl_->searching_, mdl, mode, std::move(handler),
                                                         impl_->active_hook_(), impl_->handle_,
                                                         [impl = impl_.get()] { impl->simplify_(); });
            } catch (...) {
                // NOTE: an error in a synchronous search can follow a signal
                impl_->handle_.signaled = impl_->handle_.signaled || is_app_signal(impl_->clasp_->result().signal);
                impl_->searching_ = false;
                impl_->handle_.open = false;
                throw;
            }
        }
    }
    buf().flush();
    return std::make_unique<SolveHandleFixed>();
}

void Controller::join_includes(BuiltinIncludes includes) {
    impl_->includes_ |= includes;
}

void Controller::parse_with(std::function<BuiltinIncludes(ProgramBackend *, TheoryBackend *)> const &cb) {
    impl_->check_idle_();
    if (impl_->opts_.mode == AppMode::solve) {
        auto bck = Impl::AspifBackend{*this};
        impl_->includes_ |= std::invoke(cb, &bck, &bck);
        bck.end_parse();
    } else {
        impl_->includes_ |= std::invoke(cb, nullptr, nullptr);
    }
}

void Controller::parse(std::string_view str) {
    parse_with(
        [&](ProgramBackend *bck, TheoryBackend *thy) { return impl_->grd_.parse(str, impl_->scripts_, bck, thy); });
}

void Controller::parse(std::span<std::string_view const> const &files) {
    parse_with(
        [&](ProgramBackend *bck, TheoryBackend *thy) { return impl_->grd_.parse(files, impl_->scripts_, bck, thy); });
}

void Controller::add_const(String name, Symbol value) {
    impl_->check_idle_();
    impl_->grd_.add_const(name, value);
}

class GroundHandle::Impl {
  public:
    Impl() = default;

    Impl(Impl const &) = delete;
    Impl(Impl &&other) noexcept = delete;
    auto operator=(Impl const &) -> Impl & = delete;
    auto operator=(Impl &&other) noexcept -> Impl & = delete;

    //! Start grounding in a separate thread.
    //!
    //! @param ground grounds the program without checking for open handles
    //! @param state the handle state marked as closed once grounding has stopped
    void start(std::function<GroundResult(Ground::ScriptCallback *, Util::StopFlag *)> ground, HandleState &state,
               UGroundEventHandler handler) {
        assert(!future_.valid());
        state_ = &state;
        future_ = std::async(std::launch::async, [this, ground = std::move(ground), handler = std::move(handler)] {
            try {
                auto res = ground(handler.get(), &stop_);
                if (handler) {
                    handler->finish(res);
                }
                return res;
            } catch (...) {
                if (handler) {
                    handler->finish(GroundResult::interrupted);
                }
                throw;
            }
        });
    }

    [[nodiscard]] auto wait(double timeout) -> bool {
        if (!future_.valid()) {
            return true;
        }
        if (timeout < 0) {
            future_.wait();
            return true;
        }
        return future_.wait_for(std::chrono::duration<double>(timeout)) == std::future_status::ready;
    }

    [[nodiscard]] auto get() -> GroundResult {
        if (future_.valid()) {
            res_ = future_.get();
        }
        return res_;
    }

    void cancel() {
        if (future_.valid()) {
            stop_.request_stop();
            future_.wait();
        }
    }

    void interrupt() noexcept { stop_.request_stop(); }

    ~Impl() noexcept {
        try {
            cancel();
        } catch (std::exception const &e) {
            fprintf(stderr, "panic: %s\n", e.what());
            std::terminate();
        }
        if (state_ != nullptr) {
            state_->open = false;
        }
    }

  private:
    HandleState *state_ = nullptr;
    std::future<GroundResult> future_;
    GroundResult res_ = GroundResult::interrupted;
    Util::StopFlag stop_;
};

GroundHandle::GroundHandle(Controller &controller, Input::ProgramParamVec params, UGroundEventHandler handler)
    : impl_{std::make_unique<Impl>()} {
    auto &state = controller.impl_->handle_;
    controller.impl_->check_idle_();
    state.open = true;
    impl_->start(
        [&controller, params = std::move(params)](Ground::ScriptCallback *ctx, Util::StopFlag *stop) {
            return controller.ground_(params, ctx, stop);
        },
        state, std::move(handler));
}

GroundHandle::~GroundHandle() noexcept = default;

GroundHandle::GroundHandle(GroundHandle &&other) noexcept = default;

auto GroundHandle::operator=(GroundHandle &&other) noexcept -> GroundHandle & = default;

auto GroundHandle::wait(double timeout) -> bool {
    return impl_->wait(timeout);
}

void GroundHandle::cancel() {
    impl_->cancel();
}

void GroundHandle::interrupt() noexcept {
    impl_->interrupt();
}

auto GroundHandle::get() -> GroundResult {
    return impl_->get();
}

auto Controller::start_ground(Input::ProgramParamVec params, UGroundEventHandler handler) -> GroundHandle {
    return GroundHandle{*this, std::move(params), std::move(handler)};
}

auto Controller::ground(Input::ProgramParamVec const &params, Ground::ScriptCallback *ctx, Util::StopFlag *stop)
    -> GroundResult {
    impl_->check_idle_();
    return ground_(params, ctx, stop);
}

auto Controller::ground_(Input::ProgramParamVec const &params, Ground::ScriptCallback *ctx, Util::StopFlag *stop)
    -> GroundResult {
    auto res = GroundResult::ok;
    if (impl_->opts_.mode >= AppMode::ground) {
        impl_->grd_.check_usable();
        impl_->prepare_();
        res = impl_->grd_.ground(params, ctx != nullptr ? ctx : impl_->scripts_, stop);
#ifdef CLINGO_GC_STRESS
        // NOTE: stress test garbage collection between ground calls to find
        // symbols that are kept without being referenced; like a yield, this
        // only collects if the caller holds no further blocks, which is not
        // the case when grounding from a script callback of another ground
        {
            auto lock = GCLock{impl_->grd_.store()};
            impl_->grd_.store().gc_yield();
        }
#endif
        impl_->clasp_->ctx.report(Grounded{params});
        buf().flush();
    }
    return res;
}

void Controller::output_unprocessed_program(std::ostream &out) {
    impl_->grd_.output_unprocessed_program(out);
}

void Controller::output_program(std::ostream &out) {
    impl_->grd_.output_program(out);
}

void Controller::register_propagator(UPropagator propagator) {
    impl_->check_idle_();
    if (impl_->opts_.mode == AppMode::solve) {
        // NOTE: the propagator is stored first because clasp keeps references to it
        auto &locked = *impl_->propagators_.emplace_back(
            std::make_unique<LockedPropagator>(impl_->lock_, impl_->searching_, std::move(propagator)));
        clasp_facade().registerPropagator(locked, true);
        if (locked.hasHeuristic()) {
            clasp_facade().registerHeuristic(locked);
        }
    }
}

void Controller::discard(bool minimize, bool project) {
    impl_->check_idle_();
    auto *prg = impl_->clasp_->asp();
    if (impl_->opts_.mode != AppMode::solve || prg == nullptr) {
        throw std::runtime_error("not in solving mode");
    }
    if (minimize) {
        prg->removeMinimize();
    }
    if (project) {
        prg->removeProject();
        impl_->outputs_.clear_projected();
    }
}

auto Controller::backend() -> UBackendHandle {
    if (impl_->backend_ != nullptr && impl_->clasp_->asp() != nullptr && impl_->theory_ != nullptr) {
        impl_->check_idle_();
        impl_->grd_.check_usable();
        impl_->prepare_();
        return std::make_unique<BackendHandleImpl>(impl_->handle_, impl_->grd_, *impl_->backend_, *impl_->clasp_->asp(),
                                                   *impl_->theory_);
    }
    throw std::runtime_error("not in solving mode");
}

void Controller::Impl::simplify_() {
    if (opts_.mode != AppMode::solve || opts_.backend_type != BackendType::clasp || !clasp_->incremental() ||
        !clasp_->ctx.ok()) {
        return;
    }
    auto value = [clasp = clasp_](prg_lit_t lit) {
        auto const &prg = *clasp->asp();
        // NOTE: Externals are not simplified because they must be available in
        // domains until released.
        if (prg.isExternal(std::abs(lit))) {
            return TruthValue::unknown;
        }
        auto slit = Clasp::Asp::solverLiteral(prg, lit);
        auto val = clasp->ctx.master()->topValue(slit.var());
        if (val == Clasp::value_free) {
            return TruthValue::unknown;
        }
        return val == trueValue(slit) ? TruthValue::top : TruthValue::bot;
    };
    CLINGO_REPORT(grd_.log(), debug) << "simplify...";
    // NOTE: the grounder marks the bases, which must not change during a
    // collection
    auto lock = GCLock{grd_.store()};
    size_t rem = 0;
    size_t fact = 0;
    for (auto const &base : grd_.base().atoms()) {
        base.second->simplify(value, rem, fact);
    }
    for (auto const &base : grd_.base().projected()) {
        base.second->simplify(value, rem, fact);
    }
    CLINGO_REPORT(grd_.log(), debug) << "  removed: " << rem;
    CLINGO_REPORT(grd_.log(), debug) << "  fact: " << fact;
    out_->simplify(value);
}

void Controller::Impl::prepare_() {
    if (opts_.mode == AppMode::solve) {
        // we only have a backend in solve mode
        if (state_ == State::initial) {
            backend_->preamble(2, 0, 0, clasp_->incremental());
            backend_->begin_step();
        }
        if (state_ == State::solved) {
            backend_->begin_step();
            grd_.begin_step();
        }
        if (!clasp_->update()) {
            grd_.mark_unsat();
        }
    }
    state_ = State::grounded;
}

auto BaseView::clasp_theory() const -> Potassco::TheoryData const & {
    if (auto const *prg = clasp_program(); prg != nullptr) {
        return prg->theoryData();
    }
    static auto const empty = Potassco::TheoryData{};
    return empty;
}

auto Controller::buf() -> Util::OutputBuffer & {
    return impl_->stream_.buffer();
}

auto Controller::stream() -> Util::OutputStream & {
    return impl_->stream_;
}

auto Controller::clasp_facade() -> Clasp::ClaspFacade & {
    return *impl_->clasp_;
}

auto Controller::clasp_facade() const -> Clasp::ClaspFacade const & {
    return *impl_->clasp_;
}

auto Controller::config() -> ClingoConfig & {
    return impl_->config_;
}

auto Controller::clasp_stats() -> Potassco::AbstractStatistics const & {
    auto const *stats = impl_->clasp_->getStats();
    return stats != nullptr ? *stats : throw std::runtime_error("not in solving mode");
}

auto Controller::get_lock() -> CallbackLock & {
    return impl_->lock_;
}

void Controller::block_main(bool block) {
    impl_->block_main_ = block;
}

auto Controller::get_mode() const -> AppMode {
    return impl_->opts_.mode;
}

auto Controller::user_data() -> void *& {
    return impl_->data_;
}

void Controller::print_summary(bool final) {
    impl_->grd_.print_summary(final);
}

void Controller::accept(Ground::ProfileNode::Visitor const &visit) const {
    impl_->grd_.accept(visit);
}

void Controller::check_idle() const {
    impl_->check_idle_();
}

void Controller::check_no_handle() const {
    impl_->check_no_handle_();
}

auto Controller::grounder() -> Grounder & {
    return impl_->grd_;
}

auto Controller::grounder() const -> Grounder const & {
    return impl_->grd_;
}

auto Controller::base() -> BaseView & {
    return *impl_;
}

auto Controller::base() const -> BaseView const & {
    return *impl_;
}

} // namespace CppClingo::Control
