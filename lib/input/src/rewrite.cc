#include <clingo/input/print.hh>
#include <clingo/input/rewrite.hh>

#include <clingo/input/rewrite/compute_bounds.hh>
#include <clingo/input/rewrite/project.hh>
#include <clingo/input/rewrite/rewrite_anonymous.hh>
#include <clingo/input/rewrite/rewrite_theory.hh>
#include <clingo/input/rewrite/safety.hh>
#include <clingo/input/rewrite/simplify.hh>
#include <clingo/input/rewrite/substitute.hh>
#include <clingo/input/rewrite/unpool.hh>
#include <clingo/input/rewrite/unpool_relations.hh>
#include <clingo/input/rewrite/visit_variables.hh>

#include <clingo/core/logger.hh>

#include <string>

namespace CppClingo::Input {

namespace {

//! Rewrite an unpooled statement and add the results to a statement vector.
class RewriteUnpooled {
  public:
    RewriteUnpooled(RewriteContext &ctx, StmVec &stms) : ctx_{&ctx}, stms_{&stms} {}

    void operator()(Stm stm, std::string const &indent) const {
        auto res_project = project(ctx_->options(), stm);
        if (res_project) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "project: " << *res_project;
        }
        stm = std::move(res_project).value_or(std::move(stm));
        auto res_subst = map_params(*ctx_, stm);
        if (res_subst) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "substitute parameters: " << *res_subst;
        }
        stm = std::move(res_subst).value_or(std::move(stm));
        auto [state_stm, res_stm] = simplify(*ctx_, stm);
        if (res_stm) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "simplify: " << *res_stm;
        }
        if (state_stm != TruthValue::top) {
            unpool_relations_(std::move(res_stm).value_or(std::move(stm)), indent);
        }
    }

  private:
    void unpool_relations_(Stm stm, std::string const &indent) const {
        if (auto res_stms = unpool_relations(*ctx_, stm); res_stms) {
            for (auto &res_stm : *res_stms) {
                CLINGO_REPORT(ctx_->logger(), debug) << indent << "unpool relations: " << res_stm;
                substitute_(std::move(res_stm), indent + "  ");
            }
        } else {
            substitute_(std::move(stm), indent);
        }
    }

    void substitute_(Stm stm, std::string const &indent) const {
        // NOTE: substituting assignments simplifies the statement, which can
        // introduce relations that have to be unpooled again
        if (auto [state_sub, res_sub] = substitute(*ctx_, stm); res_sub) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "substitute assignments: " << *res_sub;
            if (state_sub != TruthValue::top) {
                unpool_relations_(*std::move(res_sub), indent + "  ");
            }
            return;
        }
        auto [state_cb, res_cb] = compute_bounds(*ctx_, stm);
        if (res_cb) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "compute bounds: " << *res_cb;
        }
        if (!state_cb) {
            return;
        }
        stm = std::move(res_cb).value_or(std::move(stm));
        auto [state_cs, res_cs] = check_safety(ctx_->logger(), stm);
        if (!state_cs) {
            ctx_->set_error();
            return;
        }
        if (res_cs) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "check safety: " << *res_cs;
        }
        stm = std::move(res_cs).value_or(std::move(stm));
        auto res_thy = rewrite_theory(*ctx_, stm);
        if (res_thy) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "theory: " << *res_thy;
        }
        stms_->emplace_back(std::move(res_thy).value_or(std::move(stm)));
    }

    RewriteContext *ctx_;
    StmVec *stms_;
};

} // namespace

void rewrite(RewriteContext &ctx, Stm const &stm, StmVec &stms) {
    ctx.init(select_variables(stm, VariableContext::all), "__A_");
    CLINGO_REPORT(ctx.logger(), debug) << "rewrite: " << stm;
    auto opt = rewrite_anonymous(stm, ctx.gen());
    if (opt) {
        CLINGO_REPORT(ctx.logger(), debug) << "  anonymous: " << *opt;
    }
    auto res = std::move(opt).value_or(stm);

    auto rewrite_unpooled = RewriteUnpooled{ctx, stms};
    if (auto unpooled = unpool(ctx, res); unpooled) {
        for (auto &stm : *unpooled) {
            CLINGO_REPORT(ctx.logger(), debug) << "  unpool: " << stm;
            rewrite_unpooled(std::move(stm), "    ");
        }
    } else {
        rewrite_unpooled(std::move(res), "  ");
    }
    if (ctx.clear_error()) {
        throw rewrite_error();
    }
}

} // namespace CppClingo::Input
