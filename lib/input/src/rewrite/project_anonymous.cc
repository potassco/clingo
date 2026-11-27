#include "transform.hh"

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/project_anonymous.hh>

namespace CppClingo::Input {

namespace {

auto is_anonymous(Term const *term) -> bool {
    if (term == nullptr) {
        return false;
    }
    auto const *var = std::get_if<TermVariable>(term);
    return var != nullptr && var->anonymous();
}

class ProjectAnonymous final : public Transformer {
  private:
    using Transformer::do_transform;

    // term

    [[nodiscard]] auto do_transform(Argument const &elem) const -> std::optional<Argument> override {
        if (auto const *term = std::get_if<Term>(&elem); is_anonymous(term)) {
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

    [[nodiscard]] auto do_transform(TermUnary const &term) const -> std::optional<Term> override {
        if (check_type(term, TermCheckType::atom, nullptr)) {
            return rewrite(term, a_rhs);
        }
        return std::nullopt;
    }

    // do not project inside arithmetic terms

    [[nodiscard]] auto do_transform([[maybe_unused]] TermAbs const &term) const -> std::optional<Term> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform([[maybe_unused]] TermBinary const &term) const -> std::optional<Term> override {
        return std::nullopt;
    }

    // theory term

    [[nodiscard]] auto do_transform([[maybe_unused]] TheoryTerm const &term) const
        -> std::optional<TheoryTerm> override {
        return std::nullopt;
    }

    // literal

    [[nodiscard]] auto do_transform([[maybe_unused]] LitComparison const &lit) const -> std::optional<Lit> override {
        return std::nullopt;
    }

    [[nodiscard]] auto do_transform(LitSymbolic const &lit) const -> std::optional<Lit> override {
        if (lit.sign() != Sign::none) {
            return rewrite(lit, a_term);
        }
        return std::nullopt;
    }

    // elements

    [[nodiscard]] auto do_transform(BdLitAggregateElement const &elem) const
        -> std::optional<BdLitAggregateElement> override {
        return rewrite(elem, a_cond);
    }

    [[nodiscard]] auto do_transform(OptimizeElement const &elem) const -> std::optional<OptimizeElement> override {
        return rewrite(elem, a_cond);
    }

    [[nodiscard]] auto do_transform(HdLitAggregateElement const &elem) const
        -> std::optional<HdLitAggregateElement> override {
        return rewrite(elem, a_lit, a_cond);
    }

    [[nodiscard]] auto do_transform(SetAggregateElement const &elem) const
        -> std::optional<SetAggregateElement> override {
        return rewrite(elem, a_cond);
    }

    // head literal

    [[nodiscard]] auto do_transform(HdLitAggregate const &lit) const -> std::optional<HdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(HdLitSetAggregate const &lit) const -> std::optional<HdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(HdLitTheoryAtom const &lit) const -> std::optional<HdLit> override {
        return rewrite(lit, a_elems);
    }

    // body literal

    [[nodiscard]] auto do_transform(BdLitAggregate const &lit) const -> std::optional<BdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(BdLitSetAggregate const &lit) const -> std::optional<BdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(BdLitTheoryAtom const &lit) const -> std::optional<BdLit> override {
        return rewrite(lit, a_elems);
    }

    [[nodiscard]] auto do_transform(BdLitSort const &lit) const -> std::optional<BdLit> override {
        return rewrite(lit, a_elems);
    }

    // statement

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
};

} // namespace

auto project_anonymous(Term const &term) -> std::optional<Term> {
    return ProjectAnonymous{}.transform(term);
}

auto project_anonymous(Lit const &lit) -> std::optional<Lit> {
    return ProjectAnonymous{}.transform(lit);
}

auto project_anonymous(HdLit const &lit) -> std::optional<HdLit> {
    return ProjectAnonymous{}.transform(lit);
}

auto project_anonymous(BdLit const &lit) -> std::optional<BdLit> {
    return ProjectAnonymous{}.transform(lit);
}

auto project_anonymous(Stm const &stm) -> std::optional<Stm> {
    return ProjectAnonymous{}.transform(stm);
}

} // namespace CppClingo::Input
