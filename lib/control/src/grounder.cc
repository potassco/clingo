#include <clingo/control/context.hh>
#include <clingo/control/grounder.hh>
#include <clingo/control/parse.hh>
#include <clingo/control/statement.hh>

#include <clingo/ground/program.hh>

#include <clingo/input/print.hh>

#include <clingo/input/rewrite/visit_variables.hh>

#include <clingo/util/type_traits.hh>
#include <clingo/util/unordered_map.hh>

#ifdef CLINGO_PROFILE
#include <gperftools/profiler.h>
#endif

#include <stdexcept>
#include <tuple>
#include <utility>

namespace CppClingo::Control {

namespace {

#ifdef CLINGO_PROFILE

//! Simple profiler to restrict profiling to selected scopes.
class Profiler {
  public:
    //! Construct the profile writing data to the given path.
    Profiler(char const *path) { ProfilerStart(path); }
    //! Stop profiling.
    ~Profiler() { ProfilerStop(); }
};

#endif

//! The builder for the ground representation.
//!
//! The builder owns the states of the component being grounded and marks
//! them when garbage is collected between instantiations.
class Builder : public Input::DependencyBuilder, public SymbolOwner {
  public:
    //! Construct the builder.
    Builder(std::pmr::monotonic_buffer_resource &mbr, Logger &log, SymbolStore &store, TheorySigVec theory_directives,
            Ground::Bases &base, Ground::ScriptCallback *context, OutputStm &out, ProfileProgram &profile,
            GroundOptions const &opts, Util::StopFlag *stop)
        : mbr_{&mbr}, log_{&log}, store_{&store}, theory_directives_{std::move(theory_directives)}, bases_{&base},
          context_{context}, out_{&out}, opts_{&opts}, profile_{&profile}, stop_{stop} {
        store_->gc_add_owner(*this);
    }
    //! Prevent copying and moving.
    Builder(Builder const &) = delete;
    //! Destroy the builder.
    ~Builder() override { store_->gc_del_owner(*this); }

    //! Mark the symbols held by the states of the current component.
    void mark(SymbolCollector &gc) const override {
        for (auto const *states : {&states_, &last_states_}) {
            for (auto const &state : *states) {
                // NOTE: states moved to the last states leave null pointers behind
                if (state != nullptr) {
                    state->mark(gc);
                }
            }
        }
    }

  private:
    //! Handle program parameters.
    void do_param(Input::ProgramParam const &param) override {
        buf_.str({});
        buf_ << "#program_" << *param.first;
        auto name = store_->string_ref(buf_.view());
        auto &base = bases_->add_base(std::make_tuple(name, param.second.size(), false));
        base.add(store_->fun_ref(name, as_symbol_span(param.second), false), Ground::StateAtom::fact,
                 [] { return size_t{1}; });
    }

    //! Handle meta statements.
    void do_meta([[maybe_unused]] std::vector<Input::Stm> const &stms) override {}

    //! Handle facts.
    void do_fact(SymbolSpan facts) override {
        for (auto const &fact : facts) {
            auto &base = bases_->add_base(std::make_tuple(fact.name(), fact.args().size(), fact.has_sign()));
            // NOTE: facts of parametrized parts are added again for every
            // grounded instance and facts of earlier steps stay facts
            if (auto [it, upd] = base.add(fact, Ground::StateAtom::fact, [this] { return out_->uid(true); });
                upd != Ground::AtomUpdate::unchanged) {
                out_->fact(fact, it->second.id);
            }
        }
    }

    //! Check whether the given atom is a fact.
    [[nodiscard]] auto do_is_fact(Symbol atom) const -> bool override {
        auto const *base = bases_->get_base(std::make_tuple(atom.name(), atom.args().size(), atom.has_sign()));
        return base != nullptr && base->is_fact(atom);
    }

    //! Check whether the given atom has been derived, is a fact, or is external.
    [[nodiscard]] auto do_has_atom(Symbol atom) const -> bool override {
        auto const *base = bases_->get_base(std::make_tuple(atom.name(), atom.args().size(), atom.has_sign()));
        return base != nullptr && base->index(atom) < base->size();
    }

    //! Check whether the base of the given signature contains atoms.
    [[nodiscard]] auto do_has_atoms(Input::Sig const &sig) const -> bool override {
        auto const *base = bases_->get_base(sig);
        return base != nullptr && base->size() > 0;
    }

    //! Translate components.
    auto do_components(Input::Components const &comps) -> GroundResult override {
        auto lin = Ground::Linearizer{*mbr_, opts_->fun, opts_->sel, opts_->assign};
        // NOTE: once a disjunction with conditional elements has been seen,
        // dependencies are recorded for all remaining components
        auto head_cycles = false;
        for (auto const &ref_comps : comps) {
            CLINGO_REPORT(*log_, debug) << "  component";
            last_states_.clear();
            for (auto const &ref_comp : ref_comps) {
                CLINGO_REPORT(*log_, debug) << "    refined component";
                // A component is classified w.r.t. previously accumulated
                // atoms. It is domain if it is positive (i.e., contains no
                // negative cycle) and all bases it depends on are domain.
                // A domain component only derives facts.
                bool domain = intersects(ref_comp.type, Input::ComponentType::positive) &&
                              std::ranges::all_of(ref_comp.depend,
                                                  [this](auto const &sig) { return bases_->add_base(sig).domain(); });
                auto gcomp = Ground::Component{domain};
                states_.clear();
                auto src_it = ref_comp.srcs.begin();
                auto src_ie = ref_comp.srcs.end();
                auto cycles = false;
                auto def_map = DefMap{};
                auto index = size_t{0};
                for (auto const &[bd, hds] : ref_comp.incomplete) {
                    for (auto const &hd : hds) {
                        def_map[hd].emplace_back(index);
                    }
                    ++index;
                }
                for (auto const &stm : ref_comp.stms) {
                    Util::unordered_map<String, size_t> var_map;
                    Input::visit_variables(
                        *stm,
                        [&var_map]([[maybe_unused]] Location const &loc, String var) {
                            var_map.try_emplace(var, var_map.size());
                        },
                        Input::VariableContext::all);
                    auto body = Ground::ULitVec{};
                    auto ctx =
                        BuildContext{*mbr_,   *log_, *store_, theory_directives_, *bases_,  ref_comp, def_map, gcomp,
                                     var_map, body,  states_, context_,           *profile_};
                    build_stm(ctx, *stm, src_it != src_ie ? *src_it++ : nullptr);
                    cycles = cycles || ctx.cycles();
                    head_cycles = head_cycles || ctx.head_cycles();
                }
                out_->record_dependencies(cycles || head_cycles);
                auto queue = Ground::Queue{stop_};
                lin.start(queue);
                for (auto const &stm : gcomp.stms()) {
                    CLINGO_REPORT(*log_, debug) << "      " << *stm;
                    lin.prepare(*stm, stm->body(), stm->important());
                }
                if (auto res = queue.process(*log_, *store_, *out_); res != GroundResult::ok) {
                    return res;
                }
                for (auto &state : states_) {
                    if (state->output_last()) {
                        last_states_.emplace_back(std::move(state));
                    } else {
                        state->output(*log_, *store_, *out_);
                    }
                }
            }
            for (auto &state : last_states_) {
                state->output(*log_, *store_, *out_);
            }
            out_->flush();
        }
        states_.clear();
        last_states_.clear();
        out_->record_dependencies(true);
        return GroundResult::ok;
    }

    std::pmr::monotonic_buffer_resource *mbr_;
    Logger *log_;
    SymbolStore *store_;
    TheorySigVec theory_directives_;
    Ground::Bases *bases_;
    Ground::ScriptCallback *context_;
    OutputStm *out_;
    GroundOptions const *opts_;
    ProfileProgram *profile_;
    Util::StopFlag *stop_;
    std::ostringstream buf_;
    //! The states of the refined component being grounded.
    Ground::UStateVec states_;
    //! The states to output once the component has been grounded.
    Ground::UStateVec last_states_;
};

} // namespace

//! Class storing/hiding relevant state for grounding.
struct Grounder::Impl : CppClingo::SymbolOwner {
    //! Construct the grounder implementation.
    Impl(Logger &log, SymbolStore &store, Input::RewriteOptions const &ropts, GroundOptions const &gopts,
         OutputStm &out)
        : log{&log}, store{&store}, prg{ropts}, opts{&gopts}, out{&out} {
        this->store->gc_add_owner(*this);
    }
    //! Destroy the grounder implementation.
    //!
    //! This also releases all symbols held.
    ~Impl() override { store->gc_del_owner(*this); }

    //! Mark symbols held by the grounder protecting them from garbage collection.
    //!
    //! This includes the matcher indices of the bases, which are kept for a
    //! whole ground call. The output only holds referenced symbols.
    //!
    //! NOTE: marking must not log because the logger might call back into
    //! user code while the store is locked
    void mark(SymbolCollector &gc) const override {
        for (auto const *atoms : {&bases.atoms(), &bases.aux()}) {
            for (auto const &[key, base] : *atoms) {
                gc.mark(std::get<0>(key));
                base->mark(gc);
            }
        }
        for (auto const &[key, state] : bases.projected()) {
            state->p_base().mark(gc);
        }
    }

    //! Handle meta statements after grounding.
    //!
    //! This currently handles show statements and projection directives.
    void meta() {
        bool show_all = true;
        auto show_base = [this](auto &base) {
            for (auto i = base.mark_shown(), n = base.size(); i != n; ++i) {
                auto it = base.nth(i);
                auto const &atom = it.key();
                out->show_atom(atom, it.value().id);
            }
        };
        auto hide = Util::unordered_set<Input::Sig>{};
        for (auto const &stm : prg.meta_stms()) {
            std::visit(
                [&, this]<class T>(T const &stm) {
                    if constexpr (Util::matches<T, Input::StmProjectSig>) {
                        if (auto *base = bases.get_base({stm.name(), stm.arity(), stm.sign()}); base != nullptr) {
                            for (auto i = base->mark_projected(), n = base->size(); i != n; ++i) {
                                auto atom = base->nth(i);
                                // NOTE: the projection is unconditional
                                std::ignore = out->body();
                                out->project(atom.key(), atom.value().id);
                            }
                        }
                    } else if constexpr (Util::matches<T, Input::StmShowNothing>) {
                        show_all = false;
                    } else if constexpr (Util::matches<T, Input::StmShowSig>) {
                        if (stm.value()) {
                            show_all = false;
                            if (auto *base = bases.get_base(Input::Sig{stm.name(), stm.arity(), stm.sign()});
                                base != nullptr) {
                                show_base(*base);
                            }
                        } else {
                            hide.emplace(Input::Sig{stm.name(), stm.arity(), stm.sign()});
                        }
                    }
                },
                stm);
        }
        if (show_all) {
            for (auto const &[sig, base] : bases.atoms()) {
                if (!hide.contains(sig)) {
                    show_base(*base);
                }
            }
        }
        // handle classical negation
        for (auto const &[neg_sig, neg_base] : bases.atoms()) {
            if (get<2>(neg_sig)) {
                auto old_neg = neg_base->mark_negated();
                if (auto it = bases.atoms().find({get<0>(neg_sig), get<1>(neg_sig), false});
                    it != bases.atoms().end()) {
                    auto const &pos_base = it.value();
                    auto old_pos = pos_base->mark_negated();
                    // add constraints `:- -p, p.` for each fresh atom `-p`
                    for (auto i = old_neg, e = neg_base->size(); i != e; ++i) {
                        auto jt = neg_base->nth(i);
                        // NOLINTNEXTLINE
                        if (auto kt = pos_base->find(*jt->first.flip_classical_sign()); kt) {
                            out->classical_negation(jt->second.id, kt->value().id);
                        }
                    }
                    // add constraints `:- -p, p.` for each fresh atom `p` and old atom `-p`
                    if (old_neg > 0) {
                        for (auto i = old_pos, e = pos_base->size(); i != e; ++i) {
                            auto jt = pos_base->nth(i);
                            // NOLINTNEXTLINE
                            if (auto j = neg_base->index(*jt->first.flip_classical_sign()); j < old_neg) {
                                out->classical_negation(jt->second.id, neg_base->nth(j).value().id);
                            }
                        }
                    }
                }
            }
        }
    }

    //! Parse statements into the unprocessed program.
    //!
    //! The given function runs the parse helper on the input.
    template <class F>
    auto parse(Ground::ScriptExec *code, ProgramBackend *prg_backend, TheoryBackend *thy_backend, F &&fun)
        -> BuiltinIncludes {
        // NOTE: an unsatisfiable program stays unsatisfiable, so further
        // input is dropped without parsing it; parsing would already add
        // aspif statements to the backend and execute scripts
        if (status != GroundResult::ok) {
            return BuiltinIncludes::empty;
        }
        GCLock lock{*store};
        auto add = [this](Input::Stm stm) { unprocessed_prg.add(*store, std::move(stm)); };
        auto prs = ParseHelper{*log, *store, add, code, prg_backend, thy_backend};
        return std::invoke(std::forward<F>(fun), prs);
    }

    //! Ensure that rules for all projected atoms have been added.
    void project() const {
        for (auto const &[term, base] : bases.projected()) {
            base->init(Ground::InstantiationContext{*log, *store, *out}, 0);
        }
    }

    //! Cleanup step-local state accumulated during grounding.
    //!
    //! Clears indices associated with domains.
    void clear() {
        // NOTE: the indices are allocated in the memory resource released
        // below and must not be marked anymore
        for (auto const *atoms : {&bases.atoms(), &bases.aux()}) {
            for (auto const &[key, base] : *atoms) {
                base->clear_context();
            }
        }
        for (auto const &[key, state] : bases.projected()) {
            state->p_base().clear_context();
        }
        mbr.release();
    }

    //! Memory resource for efficient allocation.
    //!
    //! This memory resource is used to build the indices of literals that are
    //! potentially used throughout a whole grounding step but are cleared afterward.
    std::pmr::monotonic_buffer_resource mbr;
    //! The logger used by the grounder.
    Logger *log;
    //! The store used by the grounder.
    SymbolStore *store;
    //! The current unprocessed program not yet added to the program.
    Input::UnprocessedProgram unprocessed_prg;
    //! The program stored in the grounder.
    Input::Program prg;
    //! Options to fine-tune grounding.
    GroundOptions const *opts;
    //! The atom and term bases.
    Ground::Bases bases;
    //! Profiling data.
    ProfileProgram profile;
    //! The output.
    OutputStm *out;
    //! The current grounding status.
    GroundResult status = GroundResult::ok;
};

Grounder::Grounder(Logger &log, SymbolStore &store, Input::RewriteOptions const &opts, GroundOptions const &gopts,
                   OutputStm &out)
    : impl_{std::make_unique<Impl>(log, store, opts, gopts, out)} {
}

Grounder::~Grounder() noexcept = default;

void Grounder::add_const(String name, Symbol value) {
    check_usable();
    if (impl_->status == GroundResult::ok) {
        auto lock = GCLock{*impl_->store};
        auto str = impl_->store->static_string("<cli>");
        auto loc = Location{Position{str, 1, 1}, Position{str, 1, 1}};
        auto val = Input::TermSymbol{loc, value};
        impl_->unprocessed_prg.add(*impl_->store,
                                   Input::StmConst{loc, Input::Precedence::override_, name, std::move(val)});
    }
}

void Grounder::join(Input::UnprocessedProgram const &prg) {
    check_usable();
    if (impl_->status == GroundResult::ok) {
        GCLock lock{*impl_->store};
        impl_->unprocessed_prg.join(prg);
    }
}

auto Grounder::parse(std::string_view str, Ground::ScriptExec *code, ProgramBackend *prg, TheoryBackend *thy)
    -> BuiltinIncludes {
    check_usable();
    CLINGO_REPORT(*impl_->log, debug) << "parsing...";
#ifdef CLINGO_PROFILE
    auto prof = Profiler{"clingo-parse.prof"};
#endif
    return impl_->parse(code, prg, thy, [str](ParseHelper &prs) { return prs.process_string(str); });
}

auto Grounder::parse(std::span<std::string_view const> const &files, Ground::ScriptExec *code, ProgramBackend *prg,
                     TheoryBackend *thy) -> BuiltinIncludes {
    check_usable();
    CLINGO_REPORT(*impl_->log, debug) << "parsing...";
#ifdef CLINGO_PROFILE
    auto prof = Profiler{"clingo-parse.prof"};
#endif
    return impl_->parse(code, prg, thy, [&files](ParseHelper &prs) { return prs.process_files(files); });
}

void Grounder::prepare_() {
    if (!impl_->unprocessed_prg.empty() && impl_->status == GroundResult::ok) {
        CLINGO_REPORT(*impl_->log, debug) << "preparing...";
        GCLock lock{*impl_->store};
        // NOTE: a failed join leaves the program unchanged, so the
        // unprocessed program is dropped either way
        auto prg = std::move(impl_->unprocessed_prg);
        impl_->unprocessed_prg.clear();
        impl_->prg.join(*impl_->log, *impl_->store, prg);
    }
}

auto Grounder::const_map() -> Input::ConstMap const & {
    prepare_();
    return impl_->prg.const_map();
}

void Grounder::print_summary(bool final) {
    auto p = impl_->prg.profile();
    auto f = final ? Input::ProfileFlags::accu : Input::ProfileFlags::step;
    if (intersects(p, f)) {
        auto d = intersects(p, Input::ProfileFlags::detailed) ? Ground::ProfileDetail::detailed
                                                              : Ground::ProfileDetail::compact;
        auto t = final ? Ground::ProfileType::accu : Ground::ProfileType::step;
        impl_->profile.print(std::cerr, t, d);
    }
}

void Grounder::accept(Ground::ProfileNode::Visitor const &visit) const {
    impl_->profile.accept(visit);
}

void Grounder::begin_step() {
    impl_->bases.begin_step(impl_->out->next_uid());
}

void Grounder::mark_unsat() {
    if (impl_->status == GroundResult::ok) {
        impl_->status = GroundResult::unsatisfiable;
    }
}

void Grounder::check_usable() const {
    if (impl_->status == GroundResult::interrupted) {
        throw std::logic_error{"grounding was interrupted or failed before"};
    }
}

auto Grounder::ground(Input::ProgramParamVec const &params, Ground::ScriptCallback *context, Util::StopFlag *stop)
    -> GroundResult {
    check_usable();
    prepare_();
    CLINGO_REPORT(*impl_->log, debug) << "grounding...";
    GCLock lock{*impl_->store};
#ifdef CLINGO_PROFILE
    auto prof = Profiler{"clingo-ground.prof"};
#endif
    auto p = impl_->prg.profile();
    if (p != Input::ProfileFlags::off && !params.empty()) {
        impl_->profile.begin_step();
    }
    if (impl_->status == GroundResult::ok) {
        impl_->prg.check(*impl_->log);
        impl_->bases.clear_aux();
        // NOTE: grounding that stops early leaves partially grounded
        // components behind, which cannot be continued
        try {
            {
                // NOTE: the builder's states point into the memory released
                // by clear, so it must be destroyed before
                auto bld = Builder{impl_->mbr,   *impl_->log, *impl_->store, impl_->prg.theory_directives(),
                                   impl_->bases, context,     *impl_->out,   impl_->profile,
                                   *impl_->opts, stop};
                impl_->status = impl_->prg.analyze(*impl_->store, params, bld);
            }
            impl_->meta();
            impl_->project();
            impl_->clear();
        } catch (...) {
            // NOTE: the output is not finished because the partially grounded
            // program can neither be grounded further nor solved
            impl_->status = GroundResult::interrupted;
            impl_->clear();
            throw;
        }
    }
    impl_->out->end_ground();
    if (p != Input::ProfileFlags::off && !params.empty()) {
        impl_->profile.end_step();
    }
    return impl_->status;
}

void Grounder::output_unprocessed_program(std::ostream &out) {
    for (auto const &stm : impl_->unprocessed_prg.meta_stms()) {
        out << stm << "\n";
    }
    for (auto const &[prg_stm, stms, srcs, facts] : impl_->unprocessed_prg.parts()) {
        out << prg_stm << "\n";
        for (auto const &fact : as_symbol_span(facts)) {
            out << fact << ".\n";
        }
        for (const auto &stm : stms) {
            out << stm << "\n";
        }
    }
    out.flush();
}

void Grounder::output_program(std::ostream &out) {
    prepare_();
    GCLock lock{*impl_->store};
    impl_->prg.visit_stms(*impl_->store, [&out](auto const &stm) { out << stm << "\n"; });
    out.flush();
}

void Grounder::show(Input::SharedSig const &sig) {
    check_usable();
    prepare_();
    GCLock lock{*impl_->store};
    auto prg = Input::UnprocessedProgram{};
    auto pos = Position{impl_->store->static_string("<cmd>"), 1, 1};
    auto loc = Location{pos, pos};
    prg.add(*impl_->store, Input::StmShowSig{loc, *get<0>(sig), get<2>(sig), static_cast<int>(get<1>(sig)), true});
    impl_->prg.join(*impl_->log, *impl_->store, prg);
}

void Grounder::mark_sig(Input::Sig const &sig) {
    impl_->prg.mark_sig(sig);
}

auto Grounder::get_parts() -> std::optional<Input::StmParts> const & {
    prepare_();
    return impl_->prg.default_parts();
}

void Grounder::set_parts(std::optional<Input::StmParts> parts) {
    prepare_();
    impl_->prg.default_parts() = std::move(parts);
}

void Grounder::set_parts(Input::ProgramParamVec parts) {
    auto pos = Position{store().static_string("<cmd>"), 1, 1};
    auto loc = Location{pos, pos};
    set_parts(std::make_optional<Input::StmParts>(loc, Input::Precedence::override_, std::move(parts)));
}

auto Grounder::base() -> Ground::Bases & {
    prepare_();
    return impl_->bases;
}

auto Grounder::base() const -> Ground::Bases const & {
    return impl_->bases;
}

auto Grounder::store() const -> SymbolStore & {
    return *impl_->store;
}

auto Grounder::log() const -> Logger & {
    return *impl_->log;
}

} // namespace CppClingo::Control
