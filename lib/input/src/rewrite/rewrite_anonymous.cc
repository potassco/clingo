#include "transform.hh"

#include <clingo/input/rewrite/rewrite_anonymous.hh>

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

auto rewrite_anonymous(Stm const &stm, NameGen &gen) -> std::optional<Stm> {
    return RewriteAnonymous{gen}.transform(stm);
}

} // namespace CppClingo::Input
