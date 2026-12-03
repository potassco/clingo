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

//! Enable keep mode of a rewrite context for the lifetime of the object.
class KeepParts {
  public:
    explicit KeepParts(RewriteContext &ctx) : ctx_{&ctx} { ctx.keep_parts(true); }
    KeepParts(KeepParts const &) = delete;
    KeepParts(KeepParts &&) = delete;
    auto operator=(KeepParts const &) -> KeepParts & = delete;
    auto operator=(KeepParts &&) -> KeepParts & = delete;
    ~KeepParts() { ctx_->keep_parts(false); }

  private:
    RewriteContext *ctx_;
};

//! Rewrite an unpooled statement and add the results to a statement vector.
class RewriteUnpooled {
  public:
    RewriteUnpooled(RewriteContext &ctx, StmVec &stms) : ctx_{&ctx}, stms_{&stms} {}

    void operator()(Stm const &stm, std::string const &indent) const {
        static_cast<void>(ctx_->clear_removed());
        rewrite_(stm, indent);
        // NOTE: Rewriting removes parts whose truth value is fixed. To report
        // unsafe variables independently of such truth values, a statement
        // whose parts with variables have been removed is rewritten again up
        // to the safety check keeping these parts. The result is discarded.
        if (ctx_->clear_removed() && !ctx_->has_error()) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "check safety keeping removed parts:";
            auto keep = KeepParts{*ctx_};
            rewrite_(stm, indent + "  ");
        }
    }

  private:
    [[nodiscard]] auto keep() const -> bool { return ctx_->keep_parts(); }

    void rewrite_(Stm stm, std::string const &indent) const {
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
        if (state_stm != TruthValue::top || keep()) {
            unpool_relations_(std::move(res_stm).value_or(std::move(stm)), indent);
        }
    }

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

    //! Substitute assignments and continue rewriting the result.
    //!
    //! Returns false if there was nothing to substitute. If reduce is true,
    //! the substitution is only applied if it reduces the number of variables.
    [[nodiscard]] auto substitute_assignments_(Stm const &stm, std::string const &indent, bool reduce = false) const
        -> bool {
        // NOTE: substituting assignments simplifies the statement, which can
        // introduce relations that have to be unpooled again
        auto [state_sub, res_sub] = substitute(*ctx_, stm);
        if (!res_sub) {
            return false;
        }
        if (reduce && select_variables(*res_sub, VariableContext::all).size() >=
                          select_variables(stm, VariableContext::all).size()) {
            return false;
        }
        CLINGO_REPORT(ctx_->logger(), debug) << indent << "substitute assignments: " << *res_sub;
        if (state_sub != TruthValue::top || keep()) {
            unpool_relations_(*std::move(res_sub), indent + "  ");
        }
        return true;
    }

    void substitute_(Stm stm, std::string const &indent) const {
        if (substitute_assignments_(stm, indent)) {
            return;
        }
        auto [state_cb, res_cb] = compute_bounds(*ctx_, stm);
        if (res_cb) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "compute bounds: " << *res_cb;
            // NOTE: bounds can fix the value of a variable, which can then be
            // substituted (simplification can introduce auxiliary variables, so
            // this is only done if the number of variables decreases to ensure
            // termination)
            if (state_cb && substitute_assignments_(*res_cb, indent, true)) {
                return;
            }
        }
        stm = std::move(res_cb).value_or(std::move(stm));
        if (!state_cb) {
            // remove the parts with empty intervals
            auto [state_stm, res_stm] = simplify(*ctx_, stm);
            if (res_stm) {
                CLINGO_REPORT(ctx_->logger(), debug) << indent << "simplify: " << *res_stm;
            }
            if (state_stm == TruthValue::top && !keep()) {
                return;
            }
            stm = std::move(res_stm).value_or(std::move(stm));
        }
        auto [state_cs, res_cs] = check_safety(ctx_->logger(), stm);
        if (!state_cs) {
            ctx_->set_error();
            return;
        }
        if (res_cs) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "check safety: " << *res_cs;
        }
        stm = std::move(res_cs).value_or(std::move(stm));
        if (keep()) {
            return;
        }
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
            rewrite_unpooled(stm, "    ");
        }
    } else {
        rewrite_unpooled(res, "  ");
    }
    if (ctx.clear_error()) {
        throw rewrite_error();
    }
}

} // namespace CppClingo::Input
