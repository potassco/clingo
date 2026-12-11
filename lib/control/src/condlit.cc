#include <clingo/control/condlit.hh>
#include <clingo/control/literal.hh>

#include <clingo/input/print.hh> // IWYU pragma: keep (output operators used in macros or templates)

#include <clingo/ground/condlit.hh>
#include <clingo/ground/disjunction.hh>

#include <clingo/input/rewrite/unpool_relations.hh>

#include <clingo/util/type_traits.hh>

namespace CppClingo::Control {

void build_hd_lit(BuildContext &ctx, Input::HdLitDisjunction const &lit, Ground::ProfileNodeInternal *node) {
    // NOTE: conditions must not depend positively on the atoms of their
    // disjunction because the semantics is not compositional otherwise
    auto recursive = false;
    for (auto const &elem : lit.elems()) {
        if (auto const *clit = std::get_if<Input::CondLit>(&elem)) {
            for (auto const &cond : clit->cond()) {
                if (!ctx.single_pass(cond)) {
                    recursive = true;
                    CLINGO_REPORT_LOC(ctx.logger(), error, Input::location(cond))
                        << "condition of disjunction element depends positively on the disjunction:\n"
                        << "  " << lit;
                }
            }
        }
    }
    if (recursive) {
        throw ground_error();
    }

    // NOTE: disjunctions of plain atoms are grounded like normal rules; the
    // checks that no head is a fact also drop rules with heads that cannot be
    // evaluated, like empty pools
    if (std::ranges::all_of(lit.elems(), [](auto const &elem) { return std::holds_alternative<Input::Lit>(elem); })) {
        auto heads = Ground::RuleHeadVec{};
        heads.reserve(lit.elems().size());
        for (auto const &elem : lit.elems()) {
            auto head = ctx.simple_lit(std::get<Input::Lit>(elem));
            assert(head.has_value());
            heads.emplace_back(*std::move(head));
        }
        ctx.gcomp().add(std::make_unique<Ground::StmRule>(std::move(heads), std::move(ctx.body()), node));
        return;
    }

    auto vars_body = ctx.body_vars();

    auto vars_global = Ground::VariableSet{};

    using TermBase = std::pair<Ground::UTerm, Ground::AtomBase *>;
    auto elems = std::vector<std::tuple<Ground::UTerm, Ground::AtomBase *, Ground::ULitVec>>{};
    elems.reserve(lit.elems().size());
    Ground::BaseVec bases;
    bases.reserve(elems.size());
    auto has_cond = false;
    // NOTE: like empty pools, undefined terms in plain elements remove the rule
    auto can_fail = std::vector<Input::Term>{};
    for (auto const &elem : lit.elems()) {
        auto elem_vars = Ground::VariableSet{};
        // head
        auto head = std::optional<TermBase>{};
        std::visit(
            [&]<class T>(T const &lit) {
                if constexpr (Util::matches<T, Input::Lit>) {
                    if (auto const *sym = std::get_if<Input::LitSymbolic>(&lit); sym != nullptr) {
                        Input::extract_can_fail(sym->term(), can_fail);
                    }
                    ctx.with_simple_lit(lit, [&](auto sig, auto term, auto &base, auto provides) {
                        bases.emplace_back(sig, &base, std::move(provides));
                        head.emplace(std::make_pair(std::move(term), &base));
                    });
                } else {
                    ctx.with_simple_lit(lit.lit(), [&](auto sig, auto term, auto &base, auto provides) {
                        bases.emplace_back(sig, &base, std::move(provides));
                        head.emplace(std::make_pair(std::move(term), &base));
                    });
                }
            },
            elem);
        assert(head);
        head->first->vars(elem_vars);
        // condition
        auto cond = Ground::ULitVec{};
        if (auto const *clit = std::get_if<Input::CondLit>(&elem)) {
            has_cond = has_cond || !clit->cond().empty();
            cond.reserve(clit->cond().size() + 1);
            for (auto const &lit : clit->cond()) {
                build_lit(ctx, lit,
                          // NOLINTNEXTLINE
                          [&cond, &elem_vars]<class Lit>(Lit &&glit) {
                              glit->vars(elem_vars, Ground::VarSelectMode::all);
                              cond.emplace_back(std::forward<Lit>(glit));
                          });
            }
        }
        // compute global variables
        for (auto const &var : elem_vars) {
            if (vars_body.contains(var)) {
                vars_global.emplace(var);
            }
        }
        // append element
        elems.emplace_back(std::move(head->first), head->second, std::move(cond));
    }

    auto sp_body = ctx.single_pass_body();
    auto elem_priority = ctx.inc_priority();
    auto index = sp_body ? Ground::stratified_index : ctx.next_index();
    // NOTE: only elements with conditions need a translation that is aware of head cycles
    if (has_cond) {
        ctx.require_head_cycles();
    }

    // initialize state
    // NOTE: elements with the same signature have to update all their indices
    Ground::merge_bases(bases);
    auto &state = ctx.state<Ground::StateDisjunction>(std::move(bases), vars_global.release(), index, sp_body);

    Ground::ProfileNodeInternal *sub_node = nullptr;
    auto get_node = [&] {
        if (node != nullptr && sub_node == nullptr) {
            sub_node = &node->add_child(std::make_unique<Ground::ProfileNodeExpression<Input::HdLitDisjunction>>(lit));
        }
        return sub_node;
    };

    // add accumulation rules for tuples
    auto add_elem = [&](auto &state) {
        for (auto &[head, base, cond] : elems) {
            auto lit = std::make_unique<Ground::LitDisjunction>(state);
            auto const &ref = *lit;
            cond.emplace_back(std::move(lit));
            ctx.gcomp().add(std::make_unique<Ground::StmDisjunctionElem>(state, std::move(head), *base, std::move(cond),
                                                                         ref, get_node()));
        }
    };

    add_elem(state);
    if (!can_fail.empty()) {
        auto terms = Ground::UTermVec{};
        terms.reserve(can_fail.size());
        for (auto const &term : can_fail) {
            terms.emplace_back(build_term(ctx.var_map(), term));
        }
        ctx.body().emplace_back(std::make_unique<Ground::LitFailCheck>(std::move(terms)));
    }
    ctx.gcomp().add(std::make_unique<Ground::StmDisjunction>(state, std::move(ctx.body()), elem_priority, node));
}

namespace {

//! The result of analyzing a conditional literal.
struct CondLitInfo {
    //! Whether the conclusion is shifted into the premise.
    bool shift;
    //! Whether there is a conclusion that is not shifted.
    bool has_conclusion;
    //! Whether the conclusion is single-pass.
    bool sp_conclusion;
    //! Whether the premise is single-pass.
    bool sp_premise;
    //! The index of the statement gathering the empty atoms.
    size_t empty_index;
    //! The index of the statement gathering the premises.
    size_t premise_index;
    //! The index of the conditional literal.
    size_t lit_index;
};

//! Analyze the given conditional literal and return the required indices for grounding.
[[nodiscard]] auto analyze(BuildContext &ctx, Input::CondLit const &lit) -> CondLitInfo {
    assert(!Input::is_fixed(lit.lit()).value_or(false));

    auto sp_body = ctx.single_pass_body();
    auto sp_premise = intersects(ctx.type(), Input::ComponentType::single_pass) ||
                      std::ranges::all_of(lit.cond(), [&](auto const &lit) { return ctx.single_pass(lit); });
    auto sp_conclusion = ctx.single_pass(lit.lit());
    // NOTE: a single-pass conclusion is shifted into the premise
    auto shift = sp_conclusion && !Input::is_fixed(lit.lit()).has_value();
    auto has_conclusion = !sp_conclusion && !Input::is_fixed(lit.lit()).has_value();
    // NOTE: only positive conclusions need cycle information in the backend
    if (has_conclusion && !sp_premise) {
        ctx.require_cycles();
    }

    auto empty_index = Ground::stratified_index;
    auto premise_index = Ground::stratified_index;
    auto lit_index = Ground::stratified_index;

    if (!sp_premise || !sp_conclusion) {
        if (!sp_body) {
            empty_index = ctx.next_index();
        }
        if (!sp_body || !sp_premise) {
            premise_index = ctx.next_index();
        }
        lit_index = has_conclusion ? ctx.next_index() : premise_index;
    }

    return {shift, has_conclusion, sp_conclusion, sp_premise, empty_index, premise_index, lit_index};
}

} // namespace

void build_bd_lit(BuildContext &ctx, Input::BdLitConjunction const &lit, Ground::ProfileNodeInternal *node) {
    auto [shift, has_conclusion, sp_conclusion, sp_premise, empty_index, premise_index, lit_index] =
        analyze(ctx, lit.lit());
    bool domain = true;
    auto add_lit = [&](auto &body, auto &vars, auto const &lit) {
        build_lit(ctx, lit,
                  // NOLINTNEXTLINE
                  [&body, &vars, &domain]<class Lit>(Lit &&glit) {
                      glit->vars(vars, Ground::VarSelectMode::all);
                      body.emplace_back(std::forward<Lit>(glit));
                      if (domain && !body.back()->domain()) {
                          domain = false;
                      }
                  });
    };

    // convert conclusion and premise
    auto vars_lit = Ground::VariableSet{};
    auto premise = Ground::ULitVec{};
    premise.reserve(lit.lit().cond().size() + 1 + static_cast<size_t>(shift));
    for (auto const &clit : lit.lit().cond()) {
        add_lit(premise, vars_lit, clit);
    }

    if (shift) {
        add_lit(premise, vars_lit, Input::negate(lit.lit().lit()));
    }

    auto conclusion = Ground::ULitVec{};
    if (has_conclusion) {
        conclusion.reserve(2);
        add_lit(conclusion, vars_lit, lit.lit().lit());
        // NOTE: like in the single-pass case, elements whose conclusion is
        // undefined are dropped
        // NOTE: only positive symbolic literals can be multi-pass, all
        // other conclusions are shifted
        auto const *sym = std::get_if<Input::LitSymbolic>(&lit.lit().lit());
        assert(sym != nullptr && sym->sign() == Sign::none);
        auto can_fail = std::vector<Input::Term>{};
        Input::extract_can_fail(sym->term(), can_fail);
        if (!can_fail.empty()) {
            auto terms = Ground::UTermVec{};
            terms.reserve(can_fail.size());
            for (auto const &term : can_fail) {
                terms.emplace_back(build_term(ctx.var_map(), term));
            }
            premise.emplace_back(std::make_unique<Ground::LitFailCheck>(std::move(terms)));
        }
    }

    auto vars_body = ctx.body_vars();

    // initialize base
    auto vars_local = Ground::VariableVec{};
    auto vars_global = Ground::VariableVec{};
    for (auto const &x : vars_lit) {
        if (vars_body.contains(x)) {
            vars_global.emplace_back(x);
        } else {
            vars_local.emplace_back(x);
        }
    }

    Ground::ProfileNodeInternal *sub_node = nullptr;
    auto get_node = [&](bool nested) {
        if (node != nullptr && sub_node == nullptr) {
            sub_node =
                &node->add_child(std::make_unique<Ground::ProfileNodeExpression<Input::BdLitConjunction>>(lit, nested));
        }
        return sub_node;
    };

    // handle the single-pass case
    if (sp_conclusion && sp_premise) {
        assert(!has_conclusion);
        auto &state = ctx.state<Ground::StateCondLitStrat>(std::move(vars_local), std::move(vars_global), domain);
        ctx.body().emplace_back(std::make_unique<Ground::LitCondLitStrat>(state, std::move(premise), get_node(true)));
    }
    // handle the multi-pass case
    else {
        auto &state = ctx.state<Ground::StateCondLit>(std::move(vars_local), std::move(vars_global), lit_index,
                                                      has_conclusion, sp_premise, domain);

        // convert body
        auto body = Ground::copy_uvec(ctx.body());

        // create: empty(clit(G)) :- B1.
        ctx.gcomp().add(std::make_unique<Ground::StmCondLit>(Ground::StmCondLitType::empty, state, std::move(body),
                                                             ctx.inc_priority(), empty_index, get_node(false)));

        // create: premise(clit(G),L) :- empty(clit(G)), P.
        premise.insert(premise.begin(),
                       std::make_unique<Ground::LitCondLit>(Ground::LitCondLitType::empty, state, empty_index));
        ctx.gcomp().add(std::make_unique<Ground::StmCondLit>(Ground::StmCondLitType::premise, state, std::move(premise),
                                                             ctx.inc_priority(), premise_index, get_node(false)));

        // create: conclusion(clit(G),L) :- premise(clit(G),L), C.
        if (has_conclusion) {
            conclusion.insert(conclusion.begin(), std::make_unique<Ground::LitCondLit>(Ground::LitCondLitType::premise,
                                                                                       state, premise_index));
            ctx.gcomp().add(std::make_unique<Ground::StmCondLit>(Ground::StmCondLitType::conclusion, state,
                                                                 std::move(conclusion), ctx.inc_priority(), lit_index,
                                                                 get_node(false)));
        }

        // create: H :- B1, clit(G), B2.
        ctx.body().emplace_back(
            std::make_unique<Ground::LitCondLit>(Ground::LitCondLitType::lit, state, state.index()));
    }
}

} // namespace CppClingo::Control
