#include "transform.hh"

#include <clingo/input/rewrite/rewrite_anonymous.hh>
#include <clingo/input/rewrite/visit_variables.hh>

namespace CppClingo::Input {

namespace {

class RewriteAnonymous final : public Transformer {
  public:
    explicit RewriteAnonymous(NameGen &gen) : gen_{&gen} {}

  private:
    using Transformer::do_transform;

    // term

    [[nodiscard]] auto do_transform(TermVariable const &term) const -> std::optional<Term> override {
        if (term.anonymous()) {
            return TermVariable{term.loc(), gen_->new_name(), true};
        }
        return std::nullopt;
    }

    // theory

    [[nodiscard]] auto do_transform(TheoryTermVariable const &term) const -> std::optional<TheoryTerm> override {
        if (term.anonymous()) {
            return TheoryTermVariable{term.loc(), gen_->new_name(), true};
        }
        return std::nullopt;
    }

    NameGen *gen_;
};

} // namespace

[[nodiscard]] auto rewrite_anonymous(Term const &term, NameGen &gen) -> std::optional<Term> {
    return RewriteAnonymous{gen}.transform(term);
}

[[nodiscard]] auto rewrite_anonymous(TheoryTerm const &term, NameGen &gen) -> std::optional<TheoryTerm> {
    return RewriteAnonymous{gen}.transform(term);
}

[[nodiscard]] auto rewrite_anonymous(Lit const &lit, NameGen &gen) -> std::optional<Lit> {
    return RewriteAnonymous{gen}.transform(lit);
}

[[nodiscard]] auto rewrite_anonymous(HdLit const &lit, NameGen &gen) -> std::optional<HdLit> {
    return RewriteAnonymous{gen}.transform(lit);
}

[[nodiscard]] auto rewrite_anonymous(BdLit const &lit, NameGen &gen) -> std::optional<BdLit> {
    return RewriteAnonymous{gen}.transform(lit);
}

[[nodiscard]] auto rewrite_anonymous(Stm const &stm, NameGen &gen) -> std::optional<Stm> {
    return RewriteAnonymous{gen}.transform(stm);
}

} // namespace CppClingo::Input
