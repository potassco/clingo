#include "transform.hh"

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/rewrite_theory.hh>

namespace CppClingo::Input {

namespace {

class ParseTheory final : public Transformer {
  public:
    ParseTheory(Logger &log, TheoryAtomParser const &parser) : log_{&log}, parser_{&parser} {}

  private:
    using Transformer::do_transform;

    auto do_transform(HdLitTheoryAtom const &atom) const -> std::optional<HdLit> override {
        return parser_->parse(*log_, atom, fact_);
    }

    auto do_transform(BdLitTheoryAtom const &atom) const -> std::optional<BdLit> override {
        return parser_->parse(*log_, atom, fact_);
    }

    auto do_transform(StmRule const &stm) const -> std::optional<Stm> override {
        fact_ = stm.body().empty();
        return rewrite(stm, a_head, a_body);
    }

    Logger *log_;
    TheoryAtomParser const *parser_;
    mutable bool fact_ = false;
};

} // namespace

auto rewrite_theory(RewriteContext &ctx, Stm const &stm) -> std::optional<Stm> {
    return ParseTheory{ctx.logger(), ctx.parser()}.transform(stm);
}

} // namespace CppClingo::Input
