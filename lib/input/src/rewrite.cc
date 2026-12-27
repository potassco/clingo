#include <clingo/input/print.hh>
#include <clingo/input/rewrite.hh>

#include <clingo/input/rewrite/compute_bounds.hh>
#include <clingo/input/rewrite/project.hh>
#include <clingo/input/rewrite/project_anonymous.hh>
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
        // NOTE: projecting anonymous variables in negative scope affects
        // safety, so this happens before the remaining rewrites
        if (ctx_->options().project_anonymous) {
            if (auto res_anon = project_anonymous(stm); res_anon) {
                CLINGO_REPORT(ctx_->logger(), debug) << indent << "project anonymous: " << *res_anon;
                stm = *std::move(res_anon);
            }
        }
        auto res_subst = map_params(*ctx_, stm);
        if (res_subst) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "substitute parameters: " << *res_subst;
        }
        stm = std::move(res_subst).value_or(std::move(stm));
        normalize_(std::move(stm), indent, true);
    }

    //! Simplify, unpool relations, and substitute assignments until nothing
    //! changes, computing bounds in between.
    //!
    //! Simplification leaves its own result unchanged, so only unpooling
    //! relations and substituting assignments continue the recursion.
    //! Unpooling relations splits statements into simpler ones, and
    //! substitution removes assignments (see substitute).
    //!
    //! Once nothing changes, bounds are computed if requested, and the
    //! result is normalized again without computing bounds. Bound
    //! propagation is limited to a number of rounds and need not reach a
    //! fixed point, so it is not repeated on its own result. A substitution
    //! requests bounds again because it can provide new information, e.g.,
    //! substituting X=1 turns Z<X*X into Z<1. So does an aggregate that
    //! simplification evaluates to a comparison, e.g., after bounds made all
    //! its elements false. This terminates because each evaluation removes
    //! an aggregate guard and no step adds guards (unpooling relations only
    //! splits an aggregate with two guards into two aggregates with one).
    void normalize_(Stm stm, std::string const &indent, bool bounds) const {
        static_cast<void>(ctx_->clear_aggregate_evaluated());
        auto [state_stm, res_stm] = simplify(*ctx_, stm);
        if (res_stm) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "simplify: " << *res_stm;
        }
        bounds = ctx_->clear_aggregate_evaluated() || bounds;
        if (state_stm == TruthValue::top && !keep()) {
            return;
        }
        stm = std::move(res_stm).value_or(std::move(stm));
        if (auto res_stms = unpool_relations(*ctx_, stm); res_stms) {
            for (auto &res_stm : *res_stms) {
                CLINGO_REPORT(ctx_->logger(), debug) << indent << "unpool relations: " << res_stm;
                normalize_(std::move(res_stm), indent + "  ", bounds);
            }
            return;
        }
        if (auto [state_sub, res_sub] = substitute(*ctx_, stm); res_sub) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "substitute assignments: " << *res_sub;
            if (state_sub != TruthValue::top || keep()) {
                normalize_(*std::move(res_sub), indent + "  ", true);
            }
            return;
        }
        if (bounds) {
            // NOTE: bounds can fix the value of a variable, which can then be
            // substituted, and unsatisfiable bounds add empty intervals,
            // which simplification removes
            if (auto res_cb = compute_bounds(*ctx_, stm).value; res_cb) {
                CLINGO_REPORT(ctx_->logger(), debug) << indent << "compute bounds: " << *res_cb;
                normalize_(*std::move(res_cb), indent + "  ", false);
                return;
            }
        }
        finish_(std::move(stm), indent);
    }

    //! Check safety, project variables, and add the statement.
    //!
    //! Projection comes last because simplification can change how often
    //! variables occur. Projecting variables that occur once in positive
    //! literals does not affect safety.
    void finish_(Stm stm, std::string const &indent) const {
        auto [state_cs, res_cs] = check_safety(ctx_->logger(), stm);
        if (!state_cs) {
            ctx_->set_error();
            return;
        }
        if (res_cs) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "check safety: " << *res_cs;
        }
        if (keep()) {
            return;
        }
        stm = std::move(res_cs).value_or(std::move(stm));
        if (auto res_project = project(ctx_->options().project_mode, stm); res_project) {
            CLINGO_REPORT(ctx_->logger(), debug) << indent << "project: " << *res_project;
            stm = *std::move(res_project);
        }
        stms_->emplace_back(std::move(stm));
    }

    RewriteContext *ctx_;
    StmVec *stms_;
};

//! Rewrite a statement without pools in the names of theory atoms.
void rewrite_written(RewriteContext &ctx, Stm const &stm, StmVec &stms) {
    // NOTE: theory atoms are parsed first so that errors are reported once
    // per written statement and directives are checked on the written body
    auto res_thy = rewrite_theory(ctx, stm);
    if (res_thy) {
        CLINGO_REPORT(ctx.logger(), debug) << "  theory: " << *res_thy;
    }
    auto const &stm_thy = res_thy ? *res_thy : stm;
    auto opt = rewrite_anonymous(stm_thy, ctx.gen());
    if (opt) {
        CLINGO_REPORT(ctx.logger(), debug) << "  anonymous: " << *opt;
    }
    auto res = std::move(opt).value_or(stm_thy);

    auto rewrite_unpooled = RewriteUnpooled{ctx, stms};
    if (auto unpooled = unpool(ctx, res); unpooled) {
        for (auto &stm : *unpooled) {
            CLINGO_REPORT(ctx.logger(), debug) << "  unpool: " << stm;
            rewrite_unpooled(stm, "    ");
        }
    } else {
        rewrite_unpooled(res, "  ");
    }
}

} // namespace

auto rewrite(RewriteContext &ctx, Stm const &stm, StmVec &stms) -> bool {
    ctx.init(select_variables(stm, VariableContext::all), "__A_");
    CLINGO_REPORT(ctx.logger(), debug) << "rewrite: " << stm;
    if (has_pooled_theory_name(stm)) {
        // NOTE: the alternatives of a pool can refer to different theory atom
        // definitions, so they are parsed separately stopping at the first
        // error to not repeat it
        auto res = rewrite_anonymous(stm, ctx.gen()).value_or(stm);
        for (auto const &unpooled : unpool(ctx, res).value_or(StmVec{})) {
            CLINGO_REPORT(ctx.logger(), debug) << "  unpool theory: " << unpooled;
            rewrite_written(ctx, unpooled, stms);
            if (ctx.has_error()) {
                break;
            }
        }
    } else {
        rewrite_written(ctx, stm, stms);
    }
    return !ctx.clear_error();
}

} // namespace CppClingo::Input
