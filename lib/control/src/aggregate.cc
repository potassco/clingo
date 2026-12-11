#include <clingo/control/aggregate.hh>
#include <clingo/control/literal.hh>

#include <clingo/input/print.hh> // IWYU pragma: keep (output operators used in macros or templates)

#include <clingo/ground/assignment_aggregate.hh>
#include <clingo/ground/body_aggregate.hh>
#include <clingo/ground/head_aggregate.hh>
#include <clingo/ground/sort.hh>

#include <clingo/util/algorithm.hh>

namespace CppClingo::Control {

namespace {

auto init_guards(BuildContext &ctx, Ground::VariableSet &vars_global, auto &lit) {
    auto guards = Ground::GuardVec{};
    guards.reserve((lit.lhs() ? 1 : 0) + (lit.rhs() ? 1 : 0));
    if (auto const &lhs = lit.lhs()) {
        guards.emplace_back(flip(lhs->second), build_term(ctx.var_map(), lhs->first));
        guards.back().second->vars(vars_global);
    }
    if (auto const &rhs = lit.rhs()) {
        guards.emplace_back(rhs->first, build_term(ctx.var_map(), rhs->second));
        guards.back().second->vars(vars_global);
    }
    return guards;
}

//! Build the given terms and collect their variables.
void build_terms(BuildContext &ctx, auto const &terms, Ground::UTermVec &out, Ground::VariableSet &vars) {
    for (auto const &term : terms) {
        out.emplace_back(build_term(ctx.var_map(), term));
        out.back()->vars(vars);
    }
}

//! Build the condition of an aggregate element and collect its variables.
//!
//! The flags sp_elems and dom are cleared if the condition is not
//! single-pass or not domain, respectively. Additional space for the given
//! number of literals is reserved.
auto build_cond(BuildContext &ctx, auto const &elem, Ground::VariableSet &vars, bool &sp_elems, bool &dom,
                size_t reserve = 0) -> Ground::ULitVec {
    auto cond = Ground::ULitVec{};
    cond.reserve(elem.cond().size() + reserve);
    for (auto const &lit : elem.cond()) {
        sp_elems = sp_elems && ctx.single_pass(lit);
        build_lit(ctx, lit,
                  // NOLINTNEXTLINE
                  [&cond, &vars, &dom]<class Lit>(Lit &&glit) {
                      glit->vars(vars, Ground::VarSelectMode::all);
                      cond.emplace_back(std::forward<Lit>(glit));
                      dom = dom && cond.back()->domain();
                  });
    }
    return cond;
}

//! The tuples and conditions of the elements of a body or sort aggregate.
using BdElemVec = std::vector<std::tuple<Ground::UTermVec, Ground::ULitVec>>;

//! Create the element statements of body and sort aggregates.
template <class Lit> class BdElemBuilder {
  public:
    //! Construct the builder for the given literal.
    BdElemBuilder(BuildContext &ctx, Lit const &lit, Ground::ProfileNodeInternal *node, size_t priority)
        : ctx_{&ctx}, lit_{&lit}, node_{node}, priority_{priority} {}

    //! Get the profile node of the elements.
    auto node(bool nested) -> Ground::ProfileNodeInternal * {
        if (node_ != nullptr && sub_node_ == nullptr) {
            sub_node_ = &node_->add_child(std::make_unique<Ground::ProfileNodeExpression<Lit>>(*lit_, nested));
        }
        return sub_node_;
    }

    //! Get the priority of the element statements of multi-pass aggregates.
    [[nodiscard]] auto priority() const -> size_t { return priority_; }

    //! Add the element statements of a multi-pass aggregate.
    //!
    //! The rule body is appended to the conditions.
    template <class T> void add(auto &state, BdElemVec &elems) {
        for (auto &[tuple, cond] : elems) {
            auto num = cond.size();
            cond.reserve(ctx_->body().size() + cond.size());
            for (auto const &lit : ctx_->body()) {
                cond.emplace_back(lit->copy());
            }
            ctx_->gcomp().add(
                std::make_unique<T>(state, std::move(tuple), std::move(cond), num, priority_, node(false)));
        }
    }

    //! Create the elements of a single-pass aggregate.
    template <class T> auto add_sp(auto &state, BdElemVec &elems) -> std::vector<T> {
        auto stms = std::vector<T>{};
        stms.reserve(elems.size());
        for (auto &[tuple, cond] : elems) {
            stms.emplace_back(state, std::move(tuple), std::move(cond), node(true));
        }
        return stms;
    }

  private:
    BuildContext *ctx_;
    Lit const *lit_;
    Ground::ProfileNodeInternal *node_;
    Ground::ProfileNodeInternal *sub_node_ = nullptr;
    size_t priority_;
};

//! Build the tuple of an aggregate element and collect its variables.
//!
//! Count aggregates get a weight of 1. For sum aggregates, the second value
//! is true if the weight is a constant that is not a negative number, which
//! allows for translating them into sum+ aggregates.
auto build_tuple(BuildContext &ctx, AggregateFunction fun, auto const &elem, Ground::VariableSet &vars)
    -> std::pair<Ground::UTermVec, bool> {
    auto tuple = Ground::UTermVec{};
    if (fun == AggregateFunction::count) {
        tuple.reserve(elem.tuple().size() + 1);
        tuple.emplace_back(std::make_unique<Ground::TermSymbol>(elem.loc(), SymbolStore::num_ref(1)));
    } else {
        tuple.reserve(elem.tuple().size());
    }
    build_terms(ctx, elem.tuple(), tuple, vars);
    // NOTE: the tuples of count aggregates can be empty
    auto pos = fun == AggregateFunction::sum && std::visit(
                                                    []<class T>(T const &weight) {
                                                        if constexpr (Util::matches<T, Input::TermSymbol>) {
                                                            auto sym = weight.value();
                                                            return sym.type() != SymbolType::number || sym.num() >= 0;
                                                        }
                                                        return false;
                                                    },
                                                    elem.tuple().front());
    return {std::move(tuple), pos};
}

//! Get the aggregate function used for grounding.
//!
//! Count aggregates and sum aggregates whose weights are all non-negative
//! constants (pos) become sum+ aggregates.
auto ground_fun(AggregateFunction fun, bool pos) -> AggregateFunction {
    // NOTE: this slightly increases the required storage for count aggregates
    if (fun == AggregateFunction::count || pos) {
        return AggregateFunction::sump;
    }
    return fun;
}

//! Add the variables of an element that also occur in the body to the global
//! variables.
void add_global(Ground::VariableSet const &elem_vars, Ground::VariableSet const &vars_body,
                Ground::VariableSet &vars_global) {
    for (auto const &var : elem_vars) {
        if (vars_body.contains(var)) {
            vars_global.emplace(var);
        }
    }
}

} // namespace

void build_hd_lit(BuildContext &ctx, Input::HdLitAggregate const &lit, Ground::ProfileNodeInternal *node) {
    auto vars_global = Ground::VariableSet{};
    auto vars_body = ctx.body_vars();
    auto guards = init_guards(ctx, vars_global, lit);

    if (guards.empty()) {
        // NOTE: rewriting already drops elements with invalid constant
        // weights; weights of minimum and maximum aggregates are always
        // valid and count aggregates have none
        auto check_weight = [&lit](Input::HdLitAggregateElement const &elem) {
            return (lit.fun() == AggregateFunction::sum || lit.fun() == AggregateFunction::sump) &&
                   !elem.tuple().empty() && !std::holds_alternative<Input::TermSymbol>(elem.tuple().front());
        };
        // get terms that can fail
        //
        // NOTE: the head atom is part of the tuple of `{ ... }` elements but
        // not necessarily of explicit aggregates like `#count { 0: p(1/X) }`
        auto get_can_fail = [](Input::HdLitAggregateElement const &elem) {
            auto can_fail = std::vector<Input::Term>{};
            for (auto const &term : elem.tuple()) {
                Input::extract_can_fail(term, can_fail);
            }
            if (auto const *lit = std::get_if<Input::LitSymbolic>(&elem.lit()); lit != nullptr) {
                Input::extract_can_fail(lit->term(), can_fail);
            }
            return can_fail;
        };
        // NOTE: elements without condition and checks form one choice rule,
        // the others get one choice rule each; anything that is not a
        // symbolic atom is ignored
        auto is_plain = [&](Input::HdLitAggregateElement const &elem) {
            return elem.cond().empty() && !check_weight(elem) && get_can_fail(elem).empty();
        };
        auto plain = Ground::RuleHeadVec{};
        auto n = size_t{0};
        for (auto const &elem : lit.elems()) {
            if (!is_atom(elem.lit())) {
                continue;
            }
            if (is_plain(elem)) {
                auto head = ctx.simple_lit(elem.lit());
                assert(head.has_value());
                plain.emplace_back(*std::move(head));
            } else {
                ++n;
            }
        }
        // the body of the last rule is moved, the others are copies
        auto get_body = [&ctx](size_t remaining, size_t extra) {
            auto body = Ground::ULitVec{};
            if (remaining > 0) {
                body.reserve(ctx.body().size() + extra);
                for (auto const &lit : ctx.body()) {
                    body.emplace_back(lit->copy());
                }
            } else {
                body = std::move(ctx.body());
                body.reserve(body.size() + extra);
            }
            return body;
        };
        if (!plain.empty()) {
            ctx.gcomp().add(std::make_unique<Ground::StmChoiceRule>(std::move(plain), get_body(n, 0), node));
        }
        for (auto const &elem : lit.elems()) {
            if (!is_atom(elem.lit()) || is_plain(elem)) {
                continue;
            }
            --n;
            auto can_fail = get_can_fail(elem);
            auto weight = check_weight(elem);
            auto body = get_body(n, elem.cond().size() + (can_fail.empty() ? 0 : 1) + (weight ? 1 : 0));
            // condition
            for (auto const &lit : elem.cond()) {
                build_lit(ctx, lit,
                          // NOLINTNEXTLINE
                          [&body]<class Lit>(Lit &&glit) { body.emplace_back(std::forward<Lit>(glit)); });
            }
            // fail check
            if (!can_fail.empty()) {
                Ground::UTermVec terms;
                for (auto const &term : can_fail) {
                    terms.emplace_back(build_term(ctx.var_map(), term));
                }
                body.emplace_back(std::make_unique<Ground::LitFailCheck>(std::move(terms)));
            }
            // weight check
            if (weight) {
                body.emplace_back(std::make_unique<Ground::LitWeightCheck>(
                    lit.fun(), build_term(ctx.var_map(), elem.tuple().front())));
            }
            // choice rule
            auto head = ctx.simple_lit(elem.lit());
            assert(head.has_value());
            auto heads = Ground::RuleHeadVec{};
            heads.emplace_back(*std::move(head));
            ctx.gcomp().add(std::make_unique<Ground::StmChoiceRule>(std::move(heads), std::move(body), node));
        }
        return;
    }

    auto pos = lit.fun() == AggregateFunction::sum; // sum aggregate can be turned into a sum+ aggregate
    auto sp_elems = true;                           // all conditions are single-pass
    using TermBase = std::optional<std::pair<Ground::UTerm, Ground::AtomBase *>>;
    auto elems = std::vector<std::tuple<Ground::UTermVec, TermBase, Ground::ULitVec>>{};
    elems.reserve(lit.elems().size());
    auto bases = Ground::BaseVec{};
    bases.reserve(lit.elems().size());
    for (auto const &elem : lit.elems()) {
        auto elem_vars = Ground::VariableSet{};
        // tuple
        auto [tuple, elem_pos] = build_tuple(ctx, lit.fun(), elem, elem_vars);
        pos = pos && elem_pos;
        // head
        auto head = TermBase{};
        ctx.with_simple_lit(
            elem.lit(),
            [&](auto sig, auto term, auto &base, auto provides) {
                term->vars(elem_vars);
                bases.emplace_back(sig, &base, std::move(provides));
                head.emplace(std::make_pair(std::move(term), &base));
            },
            true);
        // condition (with space for the aggregate literal)
        auto dom = true;
        auto cond = build_cond(ctx, elem, elem_vars, sp_elems, dom, 1);
        add_global(elem_vars, vars_body, vars_global);
        elems.emplace_back(std::move(tuple), std::move(head), std::move(cond));
    }
    auto fun = ground_fun(lit.fun(), pos);

    auto sp_body = ctx.single_pass_body();
    auto elem_priority = ctx.inc_priority();
    auto index = sp_body ? Ground::stratified_index : ctx.next_index();

    // initialize state
    Ground::merge_bases(bases);

    auto &state = ctx.state<Ground::StateHdAggr>(std::move(bases), vars_global.release(), std::move(guards), fun, index,
                                                 sp_body, sp_elems);

    // add accumulation rules for tuples
    Ground::ProfileNodeInternal *sub_node = nullptr;
    if (node != nullptr && !elems.empty()) {
        sub_node = &node->add_child(std::make_unique<Ground::ProfileNodeExpression<Input::HdLitAggregate>>(lit));
    }
    for (auto &[tuple, head, cond] : elems) {
        auto aggr = std::make_unique<Ground::LitHdAggr>(state);
        auto const &aggr_ref = *aggr;
        cond.emplace_back(std::move(aggr));
        ctx.gcomp().add(std::make_unique<Ground::StmHdAggrElem>(state, std::move(head), std::move(tuple),
                                                                std::move(cond), aggr_ref, sub_node));
    }
    ctx.gcomp().add(std::make_unique<Ground::StmHdAggr>(state, std::move(ctx.body()), elem_priority, node));
}

void build_bd_lit(BuildContext &ctx, Input::BdLitAggregate const &lit, Ground::ProfileNodeInternal *node) {
    auto vars_global = Ground::VariableSet{};
    auto vars_body = ctx.body_vars();
    auto guards = init_guards(ctx, vars_global, lit);

    // check for assignment aggregates
    auto assign = !std::ranges::all_of(vars_global, [&vars_body](auto const &var) { return vars_body.contains(var); });

    if (assign) {
        vars_global.clear();
    }

    auto dom = true;                                // all literals in conditions are domain
    auto sp_elems = true;                           // all conditions are single-pass
    auto has_cond = false;                          // at least one element has a condition
    auto pos = lit.fun() == AggregateFunction::sum; // sum aggregate can be turned into a sum+ aggregate
    auto elems = BdElemVec{};
    elems.reserve(lit.elems().size());
    for (auto const &elem : lit.elems()) {
        auto elem_vars = Ground::VariableSet{};
        // tuple
        auto [tuple, elem_pos] = build_tuple(ctx, lit.fun(), elem, elem_vars);
        pos = pos && elem_pos;
        // condition
        auto cond = build_cond(ctx, elem, elem_vars, sp_elems, dom);
        add_global(elem_vars, vars_body, vars_global);
        has_cond = has_cond || !cond.empty();
        elems.emplace_back(std::move(tuple), std::move(cond));
    }
    auto fun = ground_fun(lit.fun(), pos);

    // NOTE: the negation of an aggregate with two guards is a disjunction,
    // which cannot be expressed with one literal per guard, so negated
    // aggregates take the general path below
    if (!has_cond && lit.sign() != Sign::once) {
        for (auto &guard : guards) {
            // the literal compares the guard term with the aggregate value
            auto cmp = flip(guard.first);
            auto tuples = std::vector<Ground::UTermVec>{};
            for (auto const &elem : elems) {
                tuples.emplace_back(Ground::copy_uvec(get<0>(elem)));
            }
            ctx.body().emplace_back(
                std::make_unique<Ground::LitSimpleAggr>(std::move(guard.second), cmp, fun, std::move(tuples)));
        }
        return;
    }

    // NOTE: the elements of single-pass aggregates are instantiated by their
    // literal and need no priority
    auto stms = BdElemBuilder{ctx, lit, node, !sp_elems ? ctx.inc_priority() : 0};
    auto index = sp_elems ? Ground::stratified_index : ctx.next_index();
    // NOTE: only sum aggregates and aggregates with != guards need a translation that is aware of cycles
    auto neq = std::ranges::any_of(guards, [](auto const &guard) { return guard.first == Relation::not_equal; });
    if (!sp_elems && (fun == AggregateFunction::sum || neq)) {
        ctx.require_cycles();
    }

    auto create_body = [&](size_t reserve) {
        auto body = Ground::ULitVec{};
        body.reserve(reserve);
        for (auto const &lit : ctx.body()) {
            body.emplace_back(lit->copy());
        }
        return body;
    };

    // add accumulation rule for neutral tuples
    auto add_empty = [&]<class T>(auto &state, Symbol neutral, Ground::ULitVec &&body) {
        ctx.gcomp().add(std::make_unique<T>(
            state, Util::make_vec<Ground::UTerm>(std::make_unique<Ground::TermSymbol>(lit.loc(), neutral)),
            std::move(body), 0, stms.priority(), stms.node(false)));
    };

    if (assign && sp_elems) {
        assert(lit.sign() == Sign::none && guards.size() == 1 && guards.front().first == Relation::equal);
        auto &state =
            ctx.state<Ground::StateAssignAggrStrat>(vars_global.release(), std::move(guards.front().second), fun, dom);
        ctx.body().emplace_back(std::make_unique<Ground::LitAssignAggrStrat>(
            state, stms.add_sp<Ground::ElemAssignAggrStrat>(state, elems)));
    } else if (assign) {
        assert(lit.sign() == Sign::none && guards.size() == 1 && guards.front().first == Relation::equal);
        auto &state =
            ctx.state<Ground::StateAssignAggr>(vars_global.release(), std::move(guards.front().second), fun, index);
        // add rule for empty case
        auto body = create_body(ctx.body().size());
        auto neutral = neutral_val(fun);
        add_empty.operator()<Ground::StmAssignAggrElem>(state, neutral, std::move(body));
        stms.add<Ground::StmAssignAggrElem>(state, elems);
        ctx.body().emplace_back(std::make_unique<Ground::LitAssignAggr>(state));
    } else if (sp_elems) {
        auto &state = ctx.state<Ground::StateBdAggrStrat>(vars_global.release(), std::move(guards), fun, dom);
        ctx.body().emplace_back(std::make_unique<Ground::LitBdAggrStrat>(
            state, stms.add_sp<Ground::ElemBdAggrStrat>(state, elems), lit.sign()));
    } else {
        auto mon = Input::reduct_is_monotone(lit.lhs(), fun, lit.rhs());
        auto &state = ctx.state<Ground::StateBdAggr>(vars_global.release(), std::move(guards), fun, index, dom, mon);
        auto body = create_body(ctx.body().size() + state.guards().size());
        auto neutral = neutral_val(fun);
        // detect if accumulation rule for empty case is necessary
        auto add_neutral = true;
        for (auto const &guard : state.guards()) {
            if (auto const *rhs = dynamic_cast<Ground::TermSymbol const *>(guard.second.get()); rhs != nullptr) {
                if (!evaluate(neutral, guard.first, rhs->symbol())) {
                    add_neutral = false;
                    break;
                }
            } else {
                body.emplace_back(std::make_unique<Ground::LitComparison>(
                    std::make_unique<Ground::TermSymbol>(lit.loc(), neutral), guard.first, guard.second->copy()));
            }
        }
        if (add_neutral) {
            add_empty.operator()<Ground::StmBdAggrElem>(state, neutral, std::move(body));
        }
        stms.add<Ground::StmBdAggrElem>(state, elems);
        ctx.body().emplace_back(std::make_unique<Ground::LitBdAggr>(state, lit.sign()));
    }
}

void build_bd_lit(BuildContext &ctx, Input::BdLitSort const &lit, Ground::ProfileNodeInternal *node) {
    auto vars_global = Ground::VariableSet{};
    auto vars_body = ctx.body_vars();
    auto lhs = build_term(ctx.var_map(), lit.lhs());

    auto dom = true;      // all literals in conditions are domain
    auto sp_elems = true; // all conditions are single-pass
    auto elems = BdElemVec{};
    elems.reserve(lit.elems().size());
    for (auto const &elem : lit.elems()) {
        auto elem_vars = Ground::VariableSet{};
        // tuple
        auto tuple = Ground::UTermVec{};
        tuple.reserve(elem.tuple().size());
        build_terms(ctx, elem.tuple(), tuple, elem_vars);
        // condition
        auto cond = build_cond(ctx, elem, elem_vars, sp_elems, dom);
        add_global(elem_vars, vars_body, vars_global);
        elems.emplace_back(std::move(tuple), std::move(cond));
    }

    // NOTE: the elements of single-pass aggregates are instantiated by their
    // literal and need no priority
    auto stms = BdElemBuilder{ctx, lit, node, !sp_elems ? ctx.inc_priority() : 0};
    if (sp_elems) {
        auto &state = ctx.state<Ground::StateSortAggrStrat>(vars_global.release(), std::move(lhs), dom);
        ctx.body().emplace_back(
            std::make_unique<Ground::LitSortAggrStrat>(state, stms.add_sp<Ground::ElemSortAggrStrat>(state, elems)));
    } else {
        auto &state = ctx.state<Ground::StateSortAggr>(vars_global.release(), std::move(lhs), ctx.next_index());
        stms.add<Ground::StmSortAggrElem>(state, elems);
        ctx.body().emplace_back(std::make_unique<Ground::LitSortAggr>(state));
    }
}

} // namespace CppClingo::Control
