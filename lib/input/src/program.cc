#include <clingo/input/print.hh> // IWYU pragma: keep (output operators used in macros or templates)
#include <clingo/input/program.hh>
#include <clingo/input/rewrite.hh>

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/dependency.hh>
#include <clingo/input/rewrite/evaluate.hh>
#include <clingo/input/rewrite/substitute.hh>

#include <clingo/util/type_traits.hh>

namespace CppClingo::Input {

void UnprocessedProgram::join(UnprocessedProgram const &other) {
    meta_stms_.insert(meta_stms_.end(), other.meta_stms_.begin(), other.meta_stms_.end());
    parts_.insert(parts_.end(), other.parts_.begin(), other.parts_.end());
}

void UnprocessedProgram::clear() {
    parts_.clear();
    meta_stms_.clear();
}

auto UnprocessedProgram::empty() const -> bool {
    return parts_.empty() && meta_stms_.empty();
}

void UnprocessedProgram::add(SymbolStore &store, Stm stm) {
    std::visit(
        [&]<class T>(T &stm) {
            if constexpr (Util::is_among<T, StmShowNothing, StmShowSig, StmScript, StmProjectSig, StmDefined, StmConst,
                                         StmTheory, StmParts>) {
                meta_stms_.emplace_back(std::move(stm));
            } else if constexpr (Util::is_among<T, StmInclude, StmComment>) {
                // ignore
            } else if constexpr (Util::matches<T, StmProgram>) {
                parts_.emplace_back(stm);
            } else {
                if (parts_.empty()) {
                    parts_.emplace_back(StmProgram{location(stm), store.string_ref("base"), StringSpan{}});
                }
                if constexpr (Util::matches<T, StmRule>) {
                    if (auto fact = is_fact(store, stm); fact) {
                        parts_.back().facts.emplace_back(std::move(fact).value());
                        return;
                    }
                }
                parts_.back().stms.emplace_back(std::move(stm));
            }
        },
        stm);
}

void Program::fill_source(ProgramPart &part) {
    if (opts_->profile != ProfileFlags::off) {
        assert(part.srcs.size() <= part.stms.size());
        for (auto it = part.stms.begin() + std::ssize(part.srcs), ie = part.stms.end(); ie != it; ++it) {
            last_source_ = sources_.insert_after(last_source_, *it);
            part.srcs.emplace_back(&*last_source_);
        }
        assert(part.srcs.size() == part.stms.size());
    }
}

auto Program::save_() const -> JoinState {
    auto parts = std::vector<PartSizes>{};
    parts.reserve(parts_.size());
    for (auto const &[sig, part] : parts_) {
        parts.push_back({part.stms.size(), part.srcs.size(), part.facts.size()});
    }
    return {
        .meta_stms = meta_stms_.size(),
        .script_stms = script_stms_.size(),
        .defined_stms = defined_stms_.size(),
        .thy_stms = thy_stms_.size(),
        .default_parts = default_parts_,
        .parts = std::move(parts),
        .last_source = last_source_,
        .const_map = const_map_,
        .provide = provide_.size(),
        .depend = depend_.size(),
    };
}

void Program::restore_(JoinState state) {
    auto truncate = [](auto &vec, size_t size) {
        vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(size), vec.end());
    };
    truncate(meta_stms_, state.meta_stms);
    truncate(script_stms_, state.script_stms);
    truncate(defined_stms_, state.defined_stms);
    truncate(thy_stms_, state.thy_stms);
    default_parts_ = std::move(state.default_parts);
    while (parts_.size() > state.parts.size()) {
        parts_.pop_back();
    }
    auto jt = state.parts.begin();
    for (auto it = parts_.begin(), ie = parts_.end(); it != ie; ++it, ++jt) {
        auto &part = it.value();
        truncate(part.stms, jt->stms);
        truncate(part.srcs, jt->srcs);
        truncate(part.facts, jt->facts);
    }
    sources_.erase_after(state.last_source, sources_.end());
    last_source_ = state.last_source;
    const_map_ = std::move(state.const_map);
    while (provide_.size() > state.provide) {
        provide_.pop_back();
    }
    while (depend_.size() > state.depend) {
        depend_.pop_back();
    }
}

void Program::join(Logger &log, SymbolStore &store, UnprocessedProgram const &prg) {
    auto state = save_();
    try {
        join_(log, store, prg);
    } catch (...) {
        restore_(std::move(state));
        throw;
    }
}

void Program::join_(Logger &log, SymbolStore &store, UnprocessedProgram const &prg) {
    // process meta statements
    std::vector<StmConst> const_stms;
    for (auto const &stm : prg.meta_stms()) {
        CppClingo::Input::analyze(stm, provide_, depend_);
        std::visit(
            [&, this]<class T>(T const &stm) {
                if constexpr (Util::is_among<T, StmTheory>) {
                    thy_stms_.emplace_back(stm);
                } else if constexpr (Util::is_among<T, StmConst>) {
                    const_stms.emplace_back(stm);
                } else if constexpr (Util::is_among<T, StmScript>) {
                    script_stms_.emplace_back(stm);
                } else if constexpr (Util::is_among<T, StmDefined>) {
                    defined_stms_.emplace_back(stm);
                } else if constexpr (Util::is_among<T, StmParts>) {
                    if (!default_parts_ || default_parts_->type() < stm.type()) {
                        default_parts_ = stm;
                    } else if (default_parts_->type() == stm.type()) {
                        CLINGO_REPORT_LOC(log, error, stm.loc())
                            << "multiple parts directives with the same precedence:\n"
                            << "  " << stm << "\n"
                            << default_parts_->loc() << ": note: previous parts directive:\n"
                            << "  " << *default_parts_;
                        throw std::runtime_error("joining failed");
                    }
                } else {
                    meta_stms_.emplace_back(stm);
                }
            },
            stm);
    }
    evaluate_const(log, store, const_stms, const_map_);

    // setup rewrite context
    auto parser = TheoryAtomParser{};
    for (auto const &stm : thy_stms_) {
        parser.add_theory(log, stm);
    }
    auto param_map = ParamMap{};
    auto ctx = RewriteContext{log, store, *opts_, parser, param_map, const_map_};
    auto failed = parser.has_error();

    // process program parts
    for (auto const &[program_stm, stms, srcs, facts] : prg.parts()) {
        auto part_it = parts_.try_emplace(Signature{program_stm.name(), program_stm.args().size()}, program_stm).first;
        param_map.clear();
        for (auto const &arg : program_stm.args()) {
            if (!param_map.emplace(arg).second) {
                CLINGO_REPORT_LOC(log, error, program_stm.loc())
                    << "duplicate parameter in program directive:\n  " << program_stm;
                failed = true;
                break;
            }
        }
        auto &res_part = part_it.value();
        fill_source(res_part);

        // process facts
        for (auto const &fact : as_symbol_span(facts)) {
            provide_.emplace(fact.name(), fact.args().size(), fact.has_classical_sign());
            std::visit(
                // NOLINTNEXTLINE
                [&part_it]<class T>(T &&x) {
                    if constexpr (Util::matches<T, Symbol>) {
                        part_it.value().facts.emplace_back(x);
                    }
                    if constexpr (Util::matches<T, Stm>) {
                        part_it.value().stms.emplace_back(std::forward<T>(x));
                    }
                },
                map_params(ctx, res_part.part.loc(), fact));
        }

        auto dst = StmVec{};
        // process rules
        for (auto const &stm : stms) {
            Stm const *src = nullptr;
            dst.clear();
            // NOTE: rewriting continues after errors to report all of them
            if (!rewrite(ctx, stm, dst)) {
                failed = true;
                continue;
            }
            for (auto &&rew : dst) {
                CppClingo::Input::analyze(rew, provide_, depend_);
                if (auto fact = is_fact(store, rew); fact) {
                    res_part.facts.emplace_back(fact.value());
                } else {
                    if (opts_->profile != ProfileFlags::off) {
                        if (src == nullptr) {
                            last_source_ = sources_.insert_after(last_source_, stm);
                            src = &*last_source_;
                        }
                        res_part.srcs.emplace_back(src);
                    }
                    res_part.stms.emplace_back(std::move(rew));
                }
            }
        }
    }
    if (failed) {
        throw rewrite_error();
    }
}

[[nodiscard]] auto Program::param_map_(SymbolStore &store, ProgramPart const &part) -> ParamUnmap {
    ParamUnmap res;
    if (!part.part.args().empty()) {
        StringSet ids;
        for (auto const &fact : as_symbol_span(part.facts)) {
            collect_ids(fact, ids);
        }
        for (auto const &stm : part.stms) {
            collect_ids(stm, ids);
        }
        auto gen = NameGen{store, std::move(ids), "__p_"};
        size_t i = 0;
        for (auto const &id : part.part.args()) {
            auto var = store.string_ref("$" + std::to_string(i));
            res.emplace(var, gen.add_name(id) ? id : gen.new_name());
            ++i;
        }
    }
    return res;
}

[[nodiscard]] auto Program::unmap_(SymbolStore &store, ParamUnmap const &pum, Stm const &stm) -> std::optional<Stm> {
    if (!pum.empty()) {
        return unmap_params(store, pum, stm);
    }
    return std::nullopt;
}

void Program::check(Logger &log) {
    for (auto it = depend_.begin() + static_cast<std::ptrdiff_t>(depend_offset_), ie = depend_.end(); it != ie; ++it) {
        if (!provide_.contains(it.key())) {
            auto const &[name, arity, sign] = it.key();
            CLINGO_REPORT_LOC(log, info_atom_undefined, it.value())
                << "undefined predicate " << (sign ? "-" : "") << *name << "/" << arity;
        }
    }
    depend_offset_ = depend_.size();
}

auto Program::theory_directives() const -> TheorySigVec {
    auto res = TheorySigVec{};
    for (auto const &thy : thy_stms_) {
        for (auto const &def : thy.atom_defs()) {
            if (def.type() == Input::TheoryAtomType::directive) {
                res.emplace_back(def.name(), def.arity());
            }
        }
    }
    std::ranges::sort(res);
    res.erase(std::ranges::unique(res).begin(), res.end());
    res.shrink_to_fit();
    return res;
}

namespace {

//! The truth value of a body literal known before grounding.
enum class Known : uint8_t {
    unknown, //!< Nothing is known.
    fact,    //!< The atom is a fact.
    false_,  //!< The atom cannot be derived.
};

//! Check what is known about the atom of a simple symbolic body literal.
auto known(SymbolStore &store, DependencyBuilder const &bld, Providers const &providers, LitSymbolic const &lit)
    -> Known {
    if (auto atom = ground_atom(store, lit.term()); atom) {
        if (bld.is_fact(*atom)) {
            return Known::fact;
        }
        if (bld.has_atom(*atom)) {
            return Known::unknown;
        }
    } else if (auto sig = signature(lit.term()); !sig || bld.has_atoms(*sig)) {
        return Known::unknown;
    }
    return providers.provides(lit.term()) ? Known::unknown : Known::false_;
}

//! Add comparisons <tt>T <= #sup</tt> for the subterms of the literal whose
//! evaluation can fail.
//!
//! The comparisons hold for all defined terms and fail for undefined ones.
void add_checks(LitSymbolic const &lit, std::vector<BdLit> &body) {
    auto can_fail = std::vector<Term>{};
    extract_can_fail(lit.term(), can_fail);
    for (auto &term : can_fail) {
        auto sup = Term{TermSymbol{lit.loc(), SymbolStore::sup()}};
        body.emplace_back(BdLitSimple{LitComparison{lit.loc(), Sign::none, std::move(term),
                                                    Util::make_vec<Guard>(Guard{Relation::less_equal, sup})}});
    }
}

//! Simplify statement bodies with facts and atoms that cannot be derived.
//!
//! Positive literals over facts and negative literals over atoms that cannot
//! be derived are removed. Statements with negative literals over facts or
//! positive literals over atoms that cannot be derived are dropped. An atom
//! cannot be derived if it is neither a fact nor has been derived or declared
//! external in an earlier step, and no head of the given statements unifies
//! with it. This removes dependencies before the dependency analysis. The
//! subterms of removed negative literals whose evaluation can fail are kept as
//! comparisons, so that grounding still drops statements with undefined terms.
//!
//! Rules that become facts are added as facts and simplify the statements
//! after them. The heads of dropped statements are still considered when
//! checking whether an atom can be derived.
void prune_bodies(SymbolStore &store, DependencyBuilder &bld, StmVec &stms, std::vector<Stm const *> *srcs) {
    auto providers = Providers{store, stms};
    auto body = std::vector<BdLit>{};
    auto j = size_t{0};
    for (size_t i = 0; i < stms.size(); ++i) {
        auto keep = std::visit(
            [&]<class T>(T const &stm) -> bool {
                if constexpr (requires(T const &x) { x.body(); }) {
                    body.clear();
                    auto changed = false;
                    for (auto const &lit : stm.body()) {
                        auto const *simple = std::get_if<BdLitSimple>(&lit);
                        auto const *sym = simple != nullptr ? std::get_if<LitSymbolic>(&simple->lit()) : nullptr;
                        if (sym != nullptr) {
                            if (auto val = known(store, bld, providers, *sym); val != Known::unknown) {
                                if ((val == Known::fact) == (sym->sign() == Sign::once)) {
                                    return false;
                                }
                                // NOTE: grounding drops the statement if a term of the
                                // removed negative literal is undefined
                                if (val == Known::false_) {
                                    add_checks(*sym, body);
                                }
                                changed = true;
                                continue;
                            }
                        }
                        body.emplace_back(lit);
                    }
                    if (changed) {
                        stms[i] = stm.update(a_body = BdLitArray{body});
                    }
                }
                return true;
            },
            stms[i]);
        if (keep) {
            if (auto fact = is_fact(store, stms[i]); fact) {
                bld.fact(SymbolVec{*fact});
                keep = false;
            }
        }
        if (keep) {
            if (i != j) {
                stms[j] = std::move(stms[i]);
                if (srcs != nullptr) {
                    (*srcs)[j] = (*srcs)[i];
                }
            }
            ++j;
        }
    }
    stms.erase(stms.begin() + static_cast<std::ptrdiff_t>(j), stms.end());
    if (srcs != nullptr) {
        srcs->resize(j);
    }
}

} // namespace

auto Program::analyze(SymbolStore &store, ProgramParamVec const &params, DependencyBuilder &bld) -> GroundResult {
    bld.meta(meta_stms_);
    auto stms = StmVec{};
    auto srcs = std::vector<Stm const *>{};
    auto sigs = Util::unordered_set<Signature>();
    auto seen = Util::unordered_set<std::reference_wrapper<ProgramParam const>>();
    seen.reserve(params.size());
    sigs.reserve(params.size());
    for (auto const &param : params) {
        if (!seen.emplace(param).second) {
            continue;
        }
        auto [sig_it, sig_ins] = sigs.emplace(Signature{*param.first, param.second.size()});
        if (auto it = parts_.find(*sig_it); it != parts_.end()) {
            fill_source(it.value());
            // NOTE: facts are not subject to parameters, so they are added once per part
            if (sig_ins) {
                bld.fact(as_symbol_span(it->second.facts));
            }
            if (it->first.second == 0) {
                stms.insert(stms.end(), it->second.stms.begin(), it->second.stms.end());
                if (opts_->profile != ProfileFlags::off) {
                    srcs.insert(srcs.end(), it->second.srcs.begin(), it->second.srcs.end());
                    assert(srcs.size() == stms.size());
                }
            } else {
                bld.param(param);
                if (sig_ins) {
                    auto loc = it->second.part.loc();
                    auto args = std::vector<Argument>{};
                    args.reserve(sig_it->second);
                    for (size_t i = 0; i < sig_it->second; ++i) {
                        args.emplace_back(TermVariable{loc, store.string_ref("$" + std::to_string(i))});
                    }
                    auto name = std::string{};
                    auto prefix = std::string_view{"#program_"};
                    name.reserve(prefix.size() + sig_it->first->size());
                    name += prefix;
                    name += sig_it->first->view();
                    auto fun =
                        TermFunction{loc, store.string_ref(name),
                                     Util::make_immutable_array<ArgumentTuple>(ArgumentTuple{std::move(args)}), false};
                    auto lit = BdLit{BdLitSimple{LitSymbolic{loc, Sign::none, std::move(fun)}}};
                    auto src_it = it->second.srcs.begin();
                    for (auto const &stm : it->second.stms) {
                        std::visit(
                            [&]<class T>(T const &stm) {
                                if constexpr (requires(T const &x) { x.body(); }) {
                                    auto body = std::vector<BdLit>{};
                                    body.reserve(stm.body().size() + 1);
                                    body.emplace_back(lit);
                                    body.insert(body.end(), stm.body().begin(), stm.body().end());
                                    stms.emplace_back(stm.update(a_body = std::move(body)));
                                    if (opts_->profile != ProfileFlags::off) {
                                        srcs.emplace_back(*src_it++);
                                    }
                                } else {
                                    throw std::logic_error("unexpected statement in analyze");
                                }
                            },
                            stm);
                    }
                }
            }
        }
    }
    auto *srcs_ptr = opts_->profile != ProfileFlags::off ? &srcs : nullptr;
    prune_bodies(store, bld, stms, srcs_ptr);
    return bld.components(CppClingo::Input::analyze(store, stms, srcs_ptr));
}

void Program::mark_sig(Input::Sig const &sig) {
    if (provide_.empty() || provide_.back() != sig) {
        provide_.emplace(sig);
    }
}

} // namespace CppClingo::Input
