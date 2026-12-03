#include "transform.hh"

#include <clingo/input/rewrite/rewrite_theory.hh>

namespace CppClingo::Input {

namespace {

class ParseTheory final : public Transformer {
  public:
    explicit ParseTheory(RewriteContext &ctx) : ctx_{&ctx} {}

    //! Check if a theory atom could not be parsed.
    [[nodiscard]] auto error() const -> bool { return error_; }

  private:
    using Transformer::do_transform;

    auto do_transform(HdLitTheoryAtom const &atom) const -> std::optional<HdLit> override { return parse_(atom); }

    auto do_transform(BdLitTheoryAtom const &atom) const -> std::optional<BdLit> override { return parse_(atom); }

    auto do_transform(StmRule const &stm) const -> std::optional<Stm> override {
        fact_ = stm.body().empty();
        return rewrite(stm, a_head, a_body);
    }

    template <bool has_sign>
    auto parse_(TheoryAtom<has_sign> const &atom) const -> std::optional<TheoryAtom<has_sign>> {
        auto res = ctx_->parser().parse(ctx_->logger(), atom, fact_);
        error_ = error_ || !res;
        return res;
    }

    RewriteContext *ctx_;
    mutable bool fact_ = false;
    mutable bool error_ = false;
};

} // namespace

auto rewrite_theory(RewriteContext &ctx, Stm const &stm) -> std::optional<Stm> {
    auto parse = ParseTheory{ctx};
    auto res = parse.transform(stm);
    if (parse.error()) {
        ctx.set_error();
        return std::nullopt;
    }
    return res;
}

} // namespace CppClingo::Input
