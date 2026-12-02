#include "transform.hh"

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/project.hh>
#include <clingo/input/rewrite/project_anonymous.hh>
#include <clingo/input/rewrite/visit_variables.hh>

#include <algorithm>

namespace CppClingo::Input {

namespace {

auto projectable(ProjectionMap project, Term const *term) -> bool {
    if (term == nullptr) {
        return false;
    }
    auto const *var = std::get_if<TermVariable>(term);
    return var != nullptr && project.projectable(var->name(), var->anonymous());
}

auto get_counts(ProjectionMap project, auto const &elem) {
    Util::unordered_map<String, size_t> counts;
    visit_variables(elem, [&project, &counts]([[maybe_unused]] Location const &loc, String var) {
        if (!project.counts().contains(var)) {
            ++counts[var];
        }
    });
    return counts;
}

class Project final : public Transformer {
  public:
    explicit Project(ProjectionMap project, bool in_classical_scope = true, bool project_lits = true)
        : project_{project}, in_classical_scope_{in_classical_scope}, project_lits_{project_lits} {}

  private:
    using Transformer::do_transform;

    // term

    [[nodiscard]] auto do_transform(Argument const &elem) const -> std::optional<Argument> override {
        if (auto const *term = std::get_if<Term>(&elem); projectable(project_, term)) {
            return {Projection{location(*term)}};
        }
        return Transformer::do_transform(elem);
    };

    [[nodiscard]] auto do_transform(TermFunction const &term) const -> std::optional<Term> override {
        if (term.external()) {
            return std::nullopt;
        }
        return rewrite(term, a_pool);
    }

    // do not project inside arithmetic terms

    [[nodiscard]] auto do_transform([[maybe_unused]] TermAbs const &term) const -> std::optional<Term> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] TermBinary const &term) const -> std::optional<Term> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(TermUnary const &term) const -> std::optional<Term> override {
        if (is_atom(term)) {
            return rewrite(term, a_rhs);
        }
        return std::nullopt;
    }

    // literal

    [[nodiscard]] auto do_transform([[maybe_unused]] LitComparison const &lit) const -> std::optional<Lit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(LitSymbolic const &lit) const -> std::optional<Lit> override {
        if (lit.sign() == Sign::none) {
            return rewrite(lit, a_term);
        }
        return std::nullopt;
    }

    // conditional literal

    [[nodiscard]] auto do_transform(CondLit const &elem) const -> std::optional<CondLit> override {
        bool project_cond = in_classical_scope_ || !is_atom(elem.lit());
        // add counts of local variables
        auto counts = get_counts(project_, elem);
        auto sub_project = Project{ProjectionMap{project_.mode(), counts}};
        // project premise
        std::optional<LitArray> res_cond = std::nullopt;
        if (project_cond) {
            res_cond = sub_project.transform(elem.cond());
        }
        if (res_cond) {
            return CondLit{elem.loc(), elem.lit(), std::move(res_cond).value_or(elem.cond())};
        }
        return std::nullopt;
    }

    // theory

    //! Project the condition of a theory element.
    //!
    //! NOTE: theory atoms do not induce cycles, so their conditions can be
    //! projected in any scope.
    [[nodiscard]] auto do_transform(TheoryElement const &elem) const -> std::optional<TheoryElement> override {
        // add counts of local variables
        auto counts = get_counts(project_, elem);
        auto sub_project = Project{ProjectionMap{project_.mode(), counts}};
        return sub_project.rewrite(elem, a_cond);
    }

    // aggregate

    [[nodiscard]] auto do_transform(SetAggregateElement const &elem) const
        -> std::optional<SetAggregateElement> override {
        // add counts of local variables
        auto counts = get_counts(project_, elem);
        auto sub_project = Project{ProjectionMap{project_.mode(), counts}};
        // project literals in condition
        return sub_project.rewrite(elem, a_cond);
    }

    // head literal

    [[nodiscard]] auto do_transform(HdLitDisjunctionElement const &elem) const
        -> std::optional<HdLitDisjunctionElement> override {
        return std::visit(
            [this]<class T>(T const &elem) -> std::optional<HdLitDisjunctionElement> {
                if constexpr (std::is_same_v<T, Lit>) {
                    if (!project_lits_) {
                        return std::nullopt;
                    }
                }
                return transform(elem);
            },
            elem);
    }
    [[nodiscard]] auto do_transform(HdLitDisjunction const &lit) const -> std::optional<HdLit> override {
        // only projects variables in premise (almost body literals)
        auto sub_project = Project{project_, true, false};
        return sub_project.rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(HdLitAggregateElement const &elem) const
        -> std::optional<HdLitAggregateElement> override {
        // counts of local variables
        auto counts = get_counts(project_, elem);
        auto sub_project = Project{ProjectionMap{project_.mode(), counts}};
        // project literals in condition
        return sub_project.rewrite(elem, a_cond);
    }

    // Note that we can always project in conditions. Semantic-wise a head
    // aggregate is a shortcut for a choice rule + a body aggregate in an
    // integrity constraint.

    [[nodiscard]] auto do_transform(HdLitAggregate const &lit) const -> std::optional<HdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(HdLitSetAggregate const &lit) const -> std::optional<HdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] HdLitSimple const &lit) const -> std::optional<HdLit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(HdLitTheoryAtom const &lit) const -> std::optional<HdLit> override {
        return rewrite(lit, a_elems);
    }

    // body literal

    [[nodiscard]] auto do_transform(BdLitConjunction const &lit) const -> std::optional<BdLit> override {
        // we project variables in premise if in classical scope,
        // we always project variables in conclusion.
        auto sub_project = Project{project_, in_classical_scope_, true};
        return sub_project.rewrite(lit, a_lit);
    }
    [[nodiscard]] auto do_transform(BdLitAggregateElement const &elem) const
        -> std::optional<BdLitAggregateElement> override {
        // counts of local variables
        auto counts = get_counts(project_, elem);
        auto sub_project = Project{ProjectionMap{project_.mode(), counts}};

        // project literals in condition
        return sub_project.rewrite(elem, a_cond);
    }

    [[nodiscard]] auto do_transform(BdLitAggregate const &lit) const -> std::optional<BdLit> override {
        if (lit.sign() != Sign::none || in_classical_scope_ ||
            !reduct_is_nonmonotone(lit.lhs(), lit.fun(), lit.rhs())) {
            return rewrite(lit, a_elems);
        }
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(BdLitSetAggregate const &lit) const -> std::optional<BdLit> override {
        if (lit.sign() != Sign::none || in_classical_scope_ ||
            !reduct_is_nonmonotone(lit.lhs(), AggregateFunction::count, lit.rhs())) {
            return rewrite(lit, a_elems);
        }
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(BdLitTheoryAtom const &lit) const -> std::optional<BdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(BdLitSort const &lit) const -> std::optional<BdLit> override {
        return rewrite(lit, a_elems);
    }

    // statement

    [[nodiscard]] auto do_transform(StmRule const &stm) const -> std::optional<Stm> override {
        // do not project projection-like rules
        if (is_atom(stm.head())) {
            auto has_atom = std::ranges::any_of(stm.body(), [](auto const &lit) { return is_atom(lit); });
            size_t n_test =
                std::count_if(stm.body().begin(), stm.body().end(), [](auto const &lit) { return is_test(lit); });
            if (has_atom && n_test == stm.body().size() - 1) {
                return std::nullopt;
            }
        }
        // NOTE: bodies of rules whose heads derive no atoms cannot be part of positive cycles
        bool in_classical_scope = !derives_atoms(stm.head());
        auto sub_project = Project{project_, in_classical_scope};
        // Note that it would be nicest to be able to have two different
        // translators for head and body because the scope setting would
        // ideally just apply to the body. In the current implementation, the
        // head literals simply set the scope themselves.
        return sub_project.rewrite(stm, a_head, a_body);
    }

    [[nodiscard]] auto do_transform(OptimizeElement const &elem) const -> std::optional<OptimizeElement> override {
        auto counts = get_counts(project_, elem);
        auto sub_project = Project{ProjectionMap{project_.mode(), counts}};
        return sub_project.rewrite(elem, a_cond);
    }

    template <class T> [[nodiscard]] auto rewrite_body(T const &stm) const -> std::optional<Stm> {
        return rewrite(stm, a_body);
    }

    [[nodiscard]] auto do_transform(StmWeakConstraint const &stm) const -> std::optional<Stm> override {
        return rewrite_body(stm);
    }

    [[nodiscard]] auto do_transform(StmShow const &stm) const -> std::optional<Stm> override {
        return rewrite_body(stm);
    }

    [[nodiscard]] auto do_transform(StmProject const &stm) const -> std::optional<Stm> override {
        return rewrite_body(stm);
    }

    [[nodiscard]] auto do_transform(StmExternal const &stm) const -> std::optional<Stm> override {
        return rewrite_body(stm);
    }

    [[nodiscard]] auto do_transform(StmEdge const &stm) const -> std::optional<Stm> override {
        return rewrite_body(stm);
    }

    [[nodiscard]] auto do_transform(StmHeuristic const &stm) const -> std::optional<Stm> override {
        return rewrite_body(stm);
    }

    ProjectionMap project_;
    bool in_classical_scope_;
    bool project_lits_;
};

} // namespace

auto ProjectionMap::projectable(String const &var, bool anonymous) const -> bool {
    if (mode_ == ProjectionMode::disabled) {
        return false;
    }
    if (mode_ == ProjectionMode::anonymous && !anonymous) {
        return false;
    }
    auto it = counts_->find(var);
    return it != counts_->end() && it->second == 1;
}

auto ProjectionMap::counts() const -> Util::unordered_map<String, size_t> const & {
    return *counts_;
}

auto ProjectionMap::mode() const -> ProjectionMode {
    return mode_;
}

auto project(Term const &term, ProjectionMap project) -> std::optional<Term> {
    return Project{project}.transform(term);
}

auto project(Lit const &lit, ProjectionMap project) -> std::optional<Lit> {
    return Project{project}.transform(lit);
}

auto project(HdLit const &lit, ProjectionMap project) -> std::optional<HdLit> {
    return Project{project}.transform(lit);
}

auto project(BdLit const &lit, ProjectionMap project, bool in_classical_scope) -> std::optional<BdLit> {
    return Project{project, in_classical_scope}.transform(lit);
}

auto project(RewriteOptions const &opts, Stm const &stm) -> std::optional<Stm> {
    std::optional<Stm> res;
    if (opts.project_mode != ProjectionMode::disabled) {
        VariableSet vars = select_variables(stm, VariableContext::global);
        Util::unordered_map<String, size_t> counts;
        counts.reserve(vars.size());
        visit_variables(
            stm,
            [&vars, &counts]([[maybe_unused]] Location const &loc, String var) {
                if (vars.contains(var)) {
                    ++counts[var];
                }
            },
            VariableContext::all);

        res = Project{ProjectionMap{opts.project_mode, counts}}.transform(stm);
    }
    if (opts.project_anonymous) {
        if (res.has_value()) {
            auto tmp = CppClingo::Input::project_anonymous(res.value());
            if (tmp.has_value()) {
                res = std::move(tmp);
            }
        } else {
            res = CppClingo::Input::project_anonymous(stm);
        }
    }
    return res;
}

} // namespace CppClingo::Input
