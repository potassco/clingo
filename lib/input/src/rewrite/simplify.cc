#include <clingo/input/print.hh>

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/evaluate.hh>
#include <clingo/input/rewrite/simplify.hh>
#include <clingo/input/rewrite/visit_variables.hh>

#include <clingo/util/algorithm.hh>
#include <clingo/util/optional.hh>
#include <clingo/util/result.hh>
#include <clingo/util/type_traits.hh>

#include <algorithm>
#include <utility>

namespace CppClingo::Input {

namespace {

//! Extend the contained vector with the given assignments.
template <class R> void extend(R &res, AuxTermVec &aux, bool conjunctive = true) {
    for (auto &[lhs, rhs] : aux) {
        auto loc = location(lhs);
        auto rel = conjunctive ? Relation::equal : Relation::not_equal;
        auto lit = LitComparison{loc, Sign::none, std::move(lhs), Util::make_vec<Guard>(Guard{rel, std::move(rhs)})};
        if constexpr (std::is_same_v<typename R::ValueType, Lit>) {
            res.append(std::move(lit));
        } else {
            res.append(BdLitSimple{std::move(lit)});
        }
    }
}

//! Return a Boolean literal with the given location and truth value.
[[nodiscard]] auto make_constant(Location loc, bool truth) -> Lit {
    return LitBool{loc, Sign::none, truth};
}

//! Check whether the given expression contains variables.
template <class T> [[nodiscard]] auto has_variables(T const &x) -> bool {
    if constexpr (std::ranges::range<T>) {
        return std::ranges::any_of(x, [](auto const &y) { return has_variables(y); });
    } else {
        auto ret = false;
        auto fun = [&ret]([[maybe_unused]] Location const &loc, [[maybe_unused]] String var) { ret = true; };
        if constexpr (Util::is_among<T, HdLit, BdLit, Stm>) {
            visit_variables(x, fun, VariableContext::all);
        } else {
            visit_variables(x, fun);
        }
        return ret;
    }
}

//! Check whether a part can be removed because its truth value is fixed.
//!
//! In keep mode, parts with variables are kept. Otherwise, the removal of
//! variables is recorded in the context.
template <class T> [[nodiscard]] auto can_remove(RewriteContext &ctx, T const &part) -> bool {
    if (!has_variables(part)) {
        return true;
    }
    if (ctx.keep_parts()) {
        return false;
    }
    ctx.set_removed();
    return true;
}

//! Report an undefined operation.
//!
//! Nothing is reported in keep mode because the message has already been
//! reported when simplifying in normal mode.
void report_undefined(RewriteContext &ctx, Location const &loc, auto const &x) {
    if (!ctx.keep_parts()) {
        CLINGO_REPORT_LOC(ctx.logger(), info_operation_undefined, loc) << "operation undefined:\n"
                                                                       << "  " << x << "\n";
    }
}

//! Flags that only apply to the toplevel of a term.
constexpr auto toplevel_flags = SimplifyTermFlags::preserve_toplevel;

//! Check whether some value v in the interval l..u with l<u satisfies c rel v.
[[nodiscard]] auto evaluate_interval(Symbol c, Relation rel, Symbol l, Symbol u) -> bool {
    assert(l < u);
    switch (rel) {
        case Relation::equal: {
            return evaluate(c, Relation::greater_equal, l) && evaluate(c, Relation::less_equal, u);
        }
        case Relation::not_equal: {
            return true;
        }
        case Relation::less:
        case Relation::less_equal: {
            return evaluate(c, rel, u);
        }
        case Relation::greater:
        case Relation::greater_equal: {
            break;
        }
    }
    return evaluate(c, rel, l);
}

//! Ensure that the term only matches numbers.
[[nodiscard]] auto as_linear_term(Term term) -> Term {
    auto loc = location(term);
    term = TermBinary(loc, TermSymbol{loc, CppClingo::SymbolStore::num_ref(1)}, BinaryOperator::times, std::move(term));
    return TermBinary(loc, std::move(term), BinaryOperator::plus, TermSymbol{loc, CppClingo::SymbolStore::num_ref(0)});
}

//! Introduce a fresh variable for the given term.
//!
//! If linear is true, the term is assumed to be a number
//! and a linear term instead of a variable is returned.
[[nodiscard]] auto map_term(RewriteContext &ctx, Term term, bool linear = false) -> Term {
    auto loc = location(term);
    ctx.aux().emplace_back(TermVariable{loc, ctx.gen().new_name()}, std::move(term));
    return linear ? as_linear_term(ctx.aux().back().first) : ctx.aux().back().first;
}

//! Simplify a term vector.
[[nodiscard]] auto simplify_termvec(RewriteContext &ctx, TermArray const &terms) -> Util::ResultState<TermArray> {
    auto state_terms = true;
    auto res_terms = Util::ResultVec{terms};
    for (auto const &term : terms) {
        auto [state_term, res_term] = simplify(SimplifyTermFlags::none, ctx, term);
        state_terms = state_terms && state_term;
        if (state_terms) {
            res_terms.update(std::move(res_term));
        }
    }
    if (!state_terms) {
        return {false};
    }
    return {true, std::move(res_terms).as_optional()};
}

[[nodiscard]] auto all_symbol(TermArray const &terms) -> bool {
    return std::ranges::all_of(terms, is_symbol);
}

//! The detected type of a term.
enum class TermType : uint8_t {
    numeric,  //!< Term evaluates to a number.
    symbolic, //!< Term evaluates to a function.
    tuple,    //!< Term evaluates to a tuple.
    any,      //!< Term evaluates to anything.
};
//! The evaluation of the term failed.
struct TermResultFail {};
//! The evaluation resulted in a term of the given type.
struct TermResultChanged {
    TermType type;
    Term term;
};
//! The evaluation resulted in a linear term.
struct TermResultLinear {
    Term x;
    Number m;
    Number n;
};
//! The evaluation resulted in a symbol.
using TermResultSymbol = Symbol;
//! The evaluation did not change the term.
using TermResultUnchanged = TermType;
//! Variant for the different evaluation results.
using TermResult =
    std::variant<TermResultFail, TermResultSymbol, TermResultUnchanged, TermResultChanged, TermResultLinear>;

//! Construct an unchanged or changed term result depending on whether the old equals the new term or not.
[[nodiscard]] auto check_change(TermType type, Term const &old, Term new_) -> TermResult {
    if (old != new_) {
        return TermResultChanged{type, std::move(new_)};
    }
    return TermResultUnchanged{type};
}

//! Convert a linear result into a term.
[[nodiscard]] auto linear_as_term(RewriteContext &ctx, TermResultLinear res, bool simplify = true) -> Term {
    auto mxn = std::move(res.x);
    auto loc = location(mxn);
    if (!simplify || res.m != 1) {
        mxn = TermBinary(loc, TermSymbol{loc, ctx.store().num_ref(std::move(res.m))}, BinaryOperator::times,
                         std::move(mxn));
    }
    if (!simplify || res.n != 0) {
        mxn = TermBinary(loc, std::move(mxn), BinaryOperator::plus,
                         TermSymbol{loc, ctx.store().num_ref(std::move(res.n))});
    }
    return mxn;
}

//! Check if the result can evaluate to a number.
[[nodiscard]] auto is_numeric(TermResult const &res) -> bool {
    if (auto const *type = std::get_if<TermResultUnchanged>(&res); type != nullptr) {
        return *type == TermType::any || *type == TermType::numeric;
    }
    if (auto const *changed = std::get_if<TermResultChanged>(&res); changed != nullptr) {
        return changed->type == TermType::any || changed->type == TermType::numeric;
    }
    if (auto const *sym = std::get_if<TermResultSymbol>(&res); sym != nullptr) {
        return sym->type() == SymbolType::number;
    }
    return std::holds_alternative<TermResultLinear>(res);
}

//! Fold a number into the right argument of a binary operation.
//!
//! Returns false if the operation cannot be folded.
[[nodiscard]] auto fold_linear(Number const &lhs, BinaryOperator op, TermResultLinear &rhs) -> bool {
    switch (op) {
        case BinaryOperator::plus: {
            rhs.n += lhs;
            return true;
        }
        case BinaryOperator::minus: {
            rhs.m = -std::move(rhs.m);
            rhs.n = lhs - std::move(rhs.n);
            return true;
        }
        case BinaryOperator::times: {
            if (lhs == 0) {
                return false;
            }
            rhs.m *= lhs;
            rhs.n *= lhs;
            return true;
        }
        default: {
            return false;
        }
    }
}

//! Fold a number into the left argument of a binary operation.
//!
//! Returns false if the operation cannot be folded.
[[nodiscard]] auto fold_linear(TermResultLinear &lhs, BinaryOperator op, Number const &rhs) -> bool {
    switch (op) {
        case BinaryOperator::plus: {
            lhs.n += rhs;
            return true;
        }
        case BinaryOperator::minus: {
            lhs.n -= rhs;
            return true;
        }
        case BinaryOperator::times: {
            if (rhs == 0) {
                return false;
            }
            lhs.m *= rhs;
            lhs.n *= rhs;
            return true;
        }
        default: {
            return false;
        }
    }
}

//! Fold two linear terms into the left one if they share the same variable.
//!
//! If the terms cannot be folded, the constant of an addition or subtraction
//! is moved to the right term and false is returned.
[[nodiscard]] auto fold_linear(TermResultLinear &lhs, BinaryOperator op, TermResultLinear &rhs) -> bool {
    if (op != BinaryOperator::plus && op != BinaryOperator::minus) {
        return false;
    }
    if (lhs.x == rhs.x) {
        if (op == BinaryOperator::plus) {
            lhs.n += rhs.n;
            lhs.m += rhs.m;
        } else {
            lhs.n -= rhs.n;
            lhs.m -= rhs.m;
        }
        return true;
    }
    if (op == BinaryOperator::plus) {
        rhs.n += lhs.n;
    } else {
        rhs.n -= lhs.n;
    }
    lhs.n = Number(0);
    return false;
}

//! Convert term results to terms reusing the old term if possible.
class ResultAsTerm {
  public:
    ResultAsTerm(RewriteContext &ctx, Term const &term) : ctx_{&ctx}, term_{&term} {}

    //! Convert a linear result.
    [[nodiscard]] auto operator()(TermResultLinear res) -> Term {
        auto ret = linear_as_term(*ctx_, std::move(res));
        return ret != *term_ ? std::move(ret) : static_cast<Term>(*term_);
    }

    //! Convert a failed result.
    [[nodiscard]] auto operator()([[maybe_unused]] TermResultFail res) const -> Term { Util::unreachable(); }

    //! Convert an unchanged result.
    [[nodiscard]] auto operator()([[maybe_unused]] TermResultUnchanged res) const -> Term { return *term_; }

    //! Convert a changed result.
    [[nodiscard]] auto operator()(TermResultChanged res) const -> Term { return std::move(res.term); }

    //! Convert a symbol result.
    [[nodiscard]] auto operator()(TermResultSymbol res) const -> Term {
        Term ret = TermSymbol{location(*term_), res};
        return ret != *term_ ? std::move(ret) : static_cast<Term>(*term_);
    }

  private:
    //! The rewrite context.
    RewriteContext *ctx_;
    //! The original term.
    Term const *term_;
};

//! Convert results for terms of form V, -V, --V, ... where V is a variable to
//! linear results.
//!
//! The terms are operands of arithmetic operations, which are only defined
//! for numbers, and for numbers --V is V.
//!
//! The given term is the original term used for unchanged results.
[[nodiscard]] auto var_to_linear(Term const &term, TermResult res) -> TermResult {
    auto const *cur = &term;
    if (auto const *changed = std::get_if<TermResultChanged>(&res); changed != nullptr) {
        cur = &changed->term;
    } else if (!std::holds_alternative<TermResultUnchanged>(res)) {
        return res;
    }
    auto m = Number(1);
    while (true) {
        if (is_variable(*cur)) {
            return TermResultLinear{*cur, std::move(m), Number(0)};
        }
        auto const *unary = std::get_if<TermUnary>(cur);
        if (unary == nullptr || unary->op() != UnaryOperator::minus) {
            return res;
        }
        m = -std::move(m);
        cur = &unary->rhs().get();
    }
}

//! Result indicating a changed tuple.
using TupleResultChanged = std::vector<std::variant<Projection, Symbol, Term>>;
//! Result indicating an unchanged tuple.
struct TupleResultUnchanged {};
//! Result indicating a tuples that failed to simplify.
struct TupleResultFail {};
//! Variant for the different tuple evaluation results.
using TupleResult = std::variant<TupleResultFail, TupleResultUnchanged, TupleResultChanged>;

//! Convert the given simplified arguments to a symbol vector.
//!
//! The result vector must only store symbols.
auto result_as_symbol_vec(TupleResultChanged const &args_tuple) -> std::vector<Symbol> {
    std::vector<Symbol> args;
    args.reserve(args_tuple.size());
    for (auto const &arg : args_tuple) {
        args.emplace_back(std::get<Symbol>(arg));
    }
    return args;
}

//! Convert the given simplified arguments to term tuple.
auto result_as_tuple(ArgumentTuple const &tuple, TupleResultChanged args_tuple) -> ArgumentTuple {
    std::vector<Argument> args;
    auto it = tuple.elems().begin();
    args.reserve(tuple.elems().size());
    for (auto &arg : args_tuple) {
        std::visit(
            [&]<class T>(T val) {
                if constexpr (std::is_same_v<T, Symbol>) {
                    args.emplace_back(TermSymbol{location(std::get<Term>(*it)), val});
                } else {
                    args.emplace_back(std::move(val));
                }
            },
            std::move(arg));
        ++it;
    }
    return ArgumentTuple{std::move(args)};
}

//! Simplify terms.
class SimplifyTerm {
  public:
    explicit SimplifyTerm(RewriteContext &ctx) : ctx_{&ctx} {}

    //! Helper to simplify the arguments of the tuple.
    //!
    //! The resulting vector is nullopt if there were no simplifications.
    //! Otherwise, each element is either a projection, a symbol if it could
    //! evaluated right away, or a term in case of some other simplification.
    auto handle_tuple(SimplifyTermFlags flags, ArgumentTuple const &tuple, bool &constant) const -> TupleResult {
        auto n = std::ptrdiff_t{0};

        TupleResult res_tuple = TupleResultUnchanged{};

        // helper to initialize the optional result vector
        auto init = [&]() -> TupleResultChanged & {
            auto *res_changed = std::get_if<TupleResultChanged>(&res_tuple);
            if (res_changed == nullptr) {
                res_changed = &res_tuple.emplace<TupleResultChanged>();
                res_changed->reserve(tuple.elems().size());
                for (auto it = tuple.elems().begin(), ie = it + n; it != ie; ++it) {
                    std::visit([res_changed](auto &&res) { res_changed->emplace_back(res); }, *it);
                }
            }
            return *res_changed;
        };

        auto simplify = [&, this]<class T>(T const &arg) -> bool {
            // projected argument
            if constexpr (std::is_same_v<T, Projection>) {
                constant = false;
                init().emplace_back(arg);
                return true;
            }
            // term argument
            if constexpr (std::is_same_v<T, Term>) {
                auto simplify = [&]<class U>(U res) -> bool {
                    // evaluation of argument failed
                    if constexpr (std::is_same_v<U, TermResultFail>) {
                        return false;
                    }
                    // argument evaluated to symbol
                    if constexpr (std::is_same_v<U, TermResultSymbol>) {
                        // see note at check_change for function/tuple visitor
                        init().emplace_back(res);
                    } else {
                        constant = false;
                    }
                    if constexpr (std::is_same_v<U, TermResultLinear>) {
                        init().emplace_back(linear_as_term(*ctx_, std::move(res), false));
                    }
                    // argument did not change
                    if constexpr (std::is_same_v<U, TermResultUnchanged>) {
                        if (auto *res_changed = std::get_if<TupleResultChanged>(&res_tuple); res_changed != nullptr) {
                            res_changed->emplace_back(arg);
                        }
                    }
                    // argument changed
                    if constexpr (std::is_same_v<U, TermResultChanged>) {
                        init().emplace_back(std::move(res.term));
                    }
                    return true;
                };
                return std::visit(simplify, (*this)(arg, flags));
            }
        };

        // evaluate arguments
        auto res = true;
        for (auto const &arg : tuple.elems()) {
            res = std::visit(simplify, arg) && res;
            ++n;
        }
        if (!res) {
            return TupleResultFail{};
        }
        return res_tuple;
    }

    //! Simplify the given term.
    auto operator()(Term const &term, SimplifyTermFlags flags) const -> TermResult {
        return std::visit(*this, term, std::variant<SimplifyTermFlags>{flags});
    }

    //! Protect from calling unindented overloads.
    auto operator()(auto const &term, SimplifyTermFlags flags) const = delete;

    //! Simplify the given symbolic term.
    auto operator()(TermSymbol const &term, [[maybe_unused]] SimplifyTermFlags flags) const -> TermResult {
        return term.value();
    }

    //! Simplify the given variable.
    auto operator()([[maybe_unused]] TermVariable const &term, [[maybe_unused]] SimplifyTermFlags flags) const
        -> TermResult {
        // a variable can represent any term
        return TermType::any;
    }

    //! Simplify the given format string.
    auto operator()(TermFormatString const &term, SimplifyTermFlags flags) const -> TermResult {
        // NOTE: Currently, there is no indicator like for functions and
        // tuples. Hence, we use any.

        bool preserve = intersects(flags, SimplifyTermFlags::preserve_toplevel);

        flags &= ~toplevel_flags;

        // simplify the elements
        auto elems = Util::ResultVec{term.elems()};
        for (auto const &elem : term.elems()) {
            auto const *field = std::get_if<FormatFieldExpression>(&elem);
            if (field == nullptr) {
                elems.keep();
                continue;
            }
            auto failed = false;
            auto lhs = std::visit(
                [&, this]<class U>(U res) -> std::optional<Term> {
                    if constexpr (std::is_same_v<U, TermResultFail>) {
                        // evaluation of argument failed
                        failed = true;
                        return std::nullopt;
                    } else if constexpr (std::is_same_v<U, TermResultSymbol>) {
                        // argument evaluated to symbol
                        return Term{TermSymbol{field->loc(), res}};
                    } else if constexpr (std::is_same_v<U, TermResultLinear>) {
                        // argument evaluated to linear term
                        return linear_as_term(*ctx_, std::move(res));
                    } else if constexpr (std::is_same_v<U, TermResultChanged>) {
                        // argument changed
                        return std::move(res.term);
                    } else {
                        // argument did not change
                        static_assert(std::is_same_v<U, TermResultUnchanged>);
                        return std::nullopt;
                    }
                },
                (*this)(*field->lhs(), flags));
            if (failed) {
                return TermResultFail{};
            }
            if (lhs.has_value() && *lhs != *field->lhs()) {
                elems.replace(field->update(a_lhs = *std::move(lhs)));
            } else {
                elems.keep();
            }
        }

        // check if we can simplify to a single string
        auto as_symbol = [](Term const &x) -> std::optional<Symbol> {
            if (auto const *sym = std::get_if<TermSymbol>(&x); sym != nullptr) {
                return sym->value();
            }
            return std::nullopt;
        };
        auto is_ground = [&as_symbol](FormatField const &x) {
            auto const *expr = std::get_if<FormatFieldExpression>(&x);
            return expr == nullptr || as_symbol(*expr->lhs()).has_value();
        };
        auto res_term = term.rewrite(a_elems = std::move(elems).as_optional());
        if (auto const &fmt = res_term ? *res_term : term; std::ranges::all_of(fmt.elems(), is_ground)) {
            if (auto res = evaluate_format(ctx_->store(), fmt, as_symbol); res.has_value()) {
                return *res;
            }
            if (!ctx_->keep_parts()) {
                report_undefined(*ctx_, term.loc(), fmt);
                return TermResultFail{};
            }
        }

        // check if the format string has to be moved into an auxiliary term
        if (!preserve && intersects(flags, SimplifyTermFlags::matchable)) {
            return TermResultChanged{TermType::any, map_term(*ctx_, std::move(res_term).value_or(term))};
        }

        // return the changed term
        if (res_term) {
            return TermResultChanged{TermType::any, *std::move(res_term)};
        }

        return TermType::any;
    }

    //! Simplify the given function term.
    auto operator()(TermFunction const &term, SimplifyTermFlags flags) const -> TermResult {
        if (term.pool().size() != 1) {
            throw std::runtime_error("functions must be unpooled before simplifying");
        }

        bool preserve = intersects(flags, SimplifyTermFlags::preserve_toplevel);

        flags &= ~toplevel_flags;
        if (term.external()) {
            // arguments of external functions are evaluated but never matched
            flags = SimplifyTermFlags::none;
        }

        bool constant = !term.external();
        auto type = term.external() ? TermType::any : TermType::symbolic;
        auto const &tuple = term.pool().front();

        // simplify arguments
        return std::visit(
            [&, this]<class T>(T res) -> TermResult {
                if constexpr (std::is_same_v<T, TupleResultFail>) {
                    return TermResultFail{};
                }
                if constexpr (std::is_same_v<T, TupleResultUnchanged>) {
                    if (term.external() && !preserve) {
                        return TermResultChanged{type, map_term(*ctx_, term)};
                    }
                    if (!constant) {
                        return type;
                    }
                    return ctx_->store().fun_ref(term.name(), {}, false);
                }
                if constexpr (std::is_same_v<T, TupleResultChanged>) {
                    if (!constant) {
                        auto fun = term.update(a_pool = PoolArray{result_as_tuple(tuple, std::move(res))});
                        if (term.external() && !preserve) {
                            return TermResultChanged{type, map_term(*ctx_, std::move(fun))};
                        }
                        // Note: this is somewhat inefficient because the
                        // equality comparison recurses into the structure
                        return check_change(type, term, std::move(fun));
                    }
                    return ctx_->store().fun_ref(term.name(), result_as_symbol_vec(std::move(res)), false);
                }
            },
            handle_tuple(flags, tuple, constant));
    }

    //! Simplify the given term tuple.
    auto operator()(TermTuple const &term, SimplifyTermFlags flags) const -> TermResult {
        if (term.pool().size() != 1 || !std::holds_alternative<ArgumentTuple>(term.pool().front())) {
            throw std::runtime_error("tuples must be unpooled before simplifying");
        }

        flags &= ~toplevel_flags;

        bool constant = true;
        auto type = TermType::tuple;
        auto const &tuple = std::get<ArgumentTuple>(term.pool().front());

        // simplify arguments
        return std::visit(
            [&, this]<class T>(T res) -> TermResult {
                if constexpr (std::is_same_v<T, TupleResultFail>) {
                    return TermResultFail{};
                }
                if constexpr (std::is_same_v<T, TupleResultUnchanged>) {
                    // unchanged term that did not evaluate to a symbol
                    if (!constant) {
                        return type;
                    }
                    return ctx_->store().tup_ref(result_as_symbol_vec({}));
                }
                if constexpr (std::is_same_v<T, TupleResultChanged>) {
                    // changed term that did not evaluate to a symbol
                    if (!constant) {
                        // Note: this is somewhat inefficient because the
                        // equality comparison recurses into the structure
                        return check_change(
                            type, term,
                            term.update(a_pool = Util::make_vec<TupleElement>(result_as_tuple(tuple, std::move(res)))));
                    }
                    return ctx_->store().tup_ref(result_as_symbol_vec(std::move(res)));
                }
                // the term evaluated to a symbol
            },
            handle_tuple(flags, tuple, constant));
    }

    //! Simplify the given absolute term.
    auto operator()(TermAbs const &term, SimplifyTermFlags flags) const -> TermResult {
        if (term.pool().size() != 1) {
            throw std::runtime_error("absolute terms must be unpooled before simplifying");
        }

        flags &= ~toplevel_flags;

        auto simplify = [&term, this]<class T>(T res) -> TermResult {
            // evaluation of argument failed
            if constexpr (std::is_same_v<T, TermResultFail>) {
                return TermResultFail{};
            }
            // the argument evaluated to a symbol
            if constexpr (std::is_same_v<T, TermResultSymbol>) {
                if (res.type() == SymbolType::number) {
                    return ctx_->store().num_ref(abs(res.num()));
                }
                return undefined_(term, term.update(a_pool = Util::make_vec<Term>(TermSymbol{term.loc(), res})));
            }
            if constexpr (std::is_same_v<T, TermResultLinear>) {
                std::vector<Term> pool;
                pool.emplace_back(linear_as_term(*ctx_, std::move(res)));
                return check_change(TermType::numeric, term, term.update(a_pool = std::move(pool)));
            }
            // the argument did not change
            if constexpr (std::is_same_v<T, TermResultUnchanged>) {
                if (res == TermType::symbolic || res == TermType::tuple) {
                    return undefined_(term, term);
                }
                return TermResultUnchanged{TermType::numeric};
            }
            // the argument changed
            if constexpr (std::is_same_v<T, TermResultChanged>) {
                auto res_term = Term{term.update(a_pool = Util::make_vec<Term>(std::move(res.term)))};
                if (res.type == TermType::symbolic || res.type == TermType::tuple) {
                    return undefined_(term, std::move(res_term));
                }
                return TermResultChanged{TermType::numeric, std::move(res_term)};
            }
        };

        return std::visit(simplify, (*this)(term.pool().front(), flags));
    }

    //! Simplify the given unary term.
    auto operator()(TermUnary const &term, SimplifyTermFlags flags) const -> TermResult {
        flags &= ~toplevel_flags;

        auto simplify = [&term, this]<class T>(T res) -> TermResult {
            // evaluation of argument failed
            if constexpr (std::is_same_v<T, TermResultFail>) {
                return TermResultFail{};
            }
            // the argument evaluated to a symbol
            if constexpr (std::is_same_v<T, TermResultSymbol>) {
                // we can always evaluate constants
                auto opt_sym = evaluate(ctx_->store(), term.op(), res);
                if (opt_sym.has_value()) {
                    return TermResultSymbol{opt_sym.value()};
                }
                return undefined_(term, term.update(a_rhs = TermSymbol{term.loc(), res}));
            }
            if constexpr (std::is_same_v<T, TermResultLinear>) {
                if (term.op() == UnaryOperator::minus) {
                    res.m = -std::move(res.m);
                    res.n = -std::move(res.n);
                    return res;
                }
                return check_change(TermType::numeric, term,
                                    term.update(a_rhs = linear_as_term(*ctx_, std::move(res))));
            }
            // check whether the operation is undefined for arguments of the given type
            auto invalid = [&term](TermType type) {
                return type == TermType::tuple || (term.op() == UnaryOperator::negate && type == TermType::symbolic);
            };
            // get type of term based on the given type of its argument (~term is always numeric)
            auto get_type = [&term](TermType type) {
                return term.op() == UnaryOperator::negate ? TermType::numeric : type;
            };
            // simplify --symbolic to symbolic and ---any to -any
            auto fold = [&term](TermType type, Term const &rhs) -> std::optional<TermResultChanged> {
                if (term.op() != UnaryOperator::minus) {
                    return std::nullopt;
                }
                auto const *rhs_unary = std::get_if<TermUnary>(&rhs);
                if (rhs_unary == nullptr || rhs_unary->op() != UnaryOperator::minus) {
                    return std::nullopt;
                }
                // --symbolic
                if (type == TermType::symbolic) {
                    return TermResultChanged{type, rhs_unary->rhs()};
                }
                auto const *rhs_rhs_unary = std::get_if<TermUnary>(&rhs_unary->rhs().get());
                if (rhs_rhs_unary == nullptr || rhs_rhs_unary->op() != UnaryOperator::minus) {
                    return std::nullopt;
                }
                // --any
                return TermResultChanged{type, rhs_unary->rhs()};
            };
            // the argument did not change
            if constexpr (std::is_same_v<T, TermType>) {
                if (invalid(res)) {
                    return undefined_(term, term);
                }
                auto type = get_type(res);
                // fold if possible
                if (auto opt_res = fold(type, term.rhs()); opt_res.has_value()) {
                    return std::move(opt_res).value();
                }
                return TermResultUnchanged{type};
            }
            // the argument changed
            if constexpr (std::is_same_v<T, TermResultChanged>) {
                if (invalid(res.type)) {
                    return undefined_(term, term.update(a_rhs = std::move(res.term)));
                }
                auto type = get_type(res.type);
                // fold if possible
                if (auto opt_res = fold(type, res.term); opt_res.has_value()) {
                    return std::move(opt_res).value();
                }
                return TermResultChanged{type, term.update(a_rhs = std::move(res.term))};
            }
        };
        return std::visit(simplify, (*this)(*term.rhs(), flags));
    }

    //! Simplify the given binary term.
    //!
    //! The results of the arguments are dispatched at runtime instead of
    //! visiting all pairs of alternatives, which keeps the number of template
    //! instantiations small.
    auto operator()(TermBinary const &term, SimplifyTermFlags flags) const -> TermResult {
        auto as_term = [this](TermResult res, Term const &orig) -> Term {
            return std::visit(ResultAsTerm{*ctx_, orig}, std::move(res));
        };
        // NOTE: failures of the arguments have already been reported (or are silent like empty intervals)
        auto failed = [](TermResult const &lhs, TermResult const &rhs) {
            return std::holds_alternative<TermResultFail>(lhs) || std::holds_alternative<TermResultFail>(rhs);
        };

        if (term.op() == BinaryOperator::dots) {
            // nested intervals are not preserved
            auto sub_flags = flags & ~toplevel_flags;
            auto res_lhs = (*this)(*term.lhs(), sub_flags);
            auto res_rhs = (*this)(*term.rhs(), sub_flags);
            if (failed(res_lhs, res_rhs)) {
                return TermResultFail{};
            }
            // NOTE: in keep mode, intervals that are empty or have
            // non-numeric bounds are kept like other intervals
            auto numeric = is_numeric(res_lhs) && is_numeric(res_rhs);
            if (!numeric && !ctx_->keep_parts()) {
                report_undefined(*ctx_, term.loc(), term);
                return TermResultFail{};
            }
            auto const *sym_lhs = std::get_if<TermResultSymbol>(&res_lhs);
            auto const *sym_rhs = std::get_if<TermResultSymbol>(&res_rhs);
            if (numeric && sym_lhs != nullptr && sym_rhs != nullptr) {
                // an empty interval behaves like a term whose evaluation fails
                if (*sym_rhs < *sym_lhs && !ctx_->keep_parts()) {
                    return TermResultFail{};
                }
                if (*sym_lhs == *sym_rhs) {
                    return *sym_lhs;
                }
            }
            auto res = term.update(a_lhs = as_term(std::move(res_lhs), term.lhs()), a_op = BinaryOperator::dots,
                                   a_rhs = as_term(std::move(res_rhs), term.rhs()));
            if (intersects(flags, SimplifyTermFlags::preserve_toplevel)) {
                return check_change(TermType::numeric, term, std::move(res));
            }
            // Note: If the surrounding term does not have to be matchable,
            // then the variable can be returned as is.
            auto var = map_term(*ctx_, std::move(res));
            if (intersects(flags, SimplifyTermFlags::matchable)) {
                return TermResultLinear{std::move(var), Number{1}, Number{0}};
            }
            return TermResultChanged{TermType::numeric, std::move(var)};
        }
        flags &= ~toplevel_flags;

        auto res_lhs = var_to_linear(*term.lhs(), (*this)(*term.lhs(), flags));
        auto res_rhs = var_to_linear(*term.rhs(), (*this)(*term.rhs(), flags));
        if (failed(res_lhs, res_rhs)) {
            return TermResultFail{};
        }
        // the operation with its simplified arguments
        auto rebuild = [&]() -> Term {
            return term.update(a_lhs = as_term(std::move(res_lhs), term.lhs()),
                               a_rhs = as_term(std::move(res_rhs), term.rhs()));
        };
        if (!is_numeric(res_lhs) || !is_numeric(res_rhs)) {
            return undefined_(term, rebuild());
        }

        auto *sym_lhs = std::get_if<TermResultSymbol>(&res_lhs);
        auto *sym_rhs = std::get_if<TermResultSymbol>(&res_rhs);
        auto *lin_lhs = std::get_if<TermResultLinear>(&res_lhs);
        auto *lin_rhs = std::get_if<TermResultLinear>(&res_rhs);

        // evaluate to symbol
        if (sym_lhs != nullptr && sym_rhs != nullptr) {
            if (auto res = evaluate(ctx_->logger(), term.loc(), ctx_->store(), *sym_lhs, term.op(), *sym_rhs);
                res.has_value()) {
                return *res;
            }
            return undefined_(term, rebuild());
        }
        // fold numbers into linear terms
        if (sym_lhs != nullptr && lin_rhs != nullptr) {
            if (fold_linear(sym_lhs->num(), term.op(), *lin_rhs)) {
                return std::move(*lin_rhs);
            }
        } else if (lin_lhs != nullptr && sym_rhs != nullptr) {
            if (fold_linear(*lin_lhs, term.op(), sym_rhs->num())) {
                return std::move(*lin_lhs);
            }
        } else if (lin_lhs != nullptr && lin_rhs != nullptr) {
            if (fold_linear(*lin_lhs, term.op(), *lin_rhs)) {
                return std::move(*lin_lhs);
            }
            return check_change(TermType::numeric, term,
                                term.update(a_lhs = linear_as_term(*ctx_, std::move(*lin_lhs)),
                                            a_rhs = linear_as_term(*ctx_, std::move(*lin_rhs))));
        }
        // none of the arguments changed
        if (std::holds_alternative<TermResultUnchanged>(res_lhs) &&
            std::holds_alternative<TermResultUnchanged>(res_rhs)) {
            return TermType::numeric;
        }
        // at least one of the arguments changed
        return check_change(TermType::numeric, term, rebuild());
    }

  private:
    //! Handle an operation whose evaluation fails.
    //!
    //! The operation is reported and its evaluation fails. In keep mode, the
    //! operation is kept instead, with its simplified arguments given by res.
    [[nodiscard]] auto undefined_(Term const &term, Term res) const -> TermResult {
        if (ctx_->keep_parts()) {
            return check_change(TermType::numeric, term, std::move(res));
        }
        report_undefined(*ctx_, location(term), term);
        return TermResultFail{};
    }

    RewriteContext *ctx_; //!< Context used during simplification.
};

//! Make a term matchable by removing terms that cannot be matched.
//!
//! If the unfailable flag is set, all terms that can evaluate to undefined are
//! removed as well. Only produces a result if one of the arguments changed;
//! there are no failures to handle.
class MakeMatchableTerm {
  public:
    using Result = std::optional<Term>;
    using ResultTuple = std::optional<std::vector<Argument>>;

    explicit MakeMatchableTerm(RewriteContext &ctx) : ctx_{&ctx} {}

    //! Make the arguments of the given tuple matchable.
    [[nodiscard]] auto handle_tuple(SimplifyTermFlags flags, ArgumentTuple const &tuple) const -> ResultTuple {
        size_t n = 0;

        ResultTuple res_tuple;

        // helper to initialize the optional result vector
        auto init = [&]() -> std::vector<Argument> & {
            if (!res_tuple.has_value()) {
                res_tuple = Util::copy_prefix(tuple.elems(), n);
            }
            return *res_tuple;
        };

        auto handle_argument = [&, this]<class T>(T const &arg) -> void {
            // projected argument
            if constexpr (std::is_same_v<T, Projection>) {
                if (res_tuple.has_value()) {
                    init().emplace_back(arg);
                }
            }
            // term argument
            if constexpr (std::is_same_v<T, Term>) {
                if (auto res_arg = (*this)(arg, flags & ~SimplifyTermFlags::nested_matchable);
                    res_arg.has_value() || res_tuple.has_value()) {
                    init().emplace_back(std::move(res_arg).value_or(arg));
                }
            }
        };

        // evaluate arguments
        for (auto const &arg : tuple.elems()) {
            std::visit(handle_argument, arg);
            ++n;
        }
        return res_tuple;
    }

    //! Make the given term matchable.
    auto operator()(Term const &term, SimplifyTermFlags flags) const -> Result {
        return std::visit(*this, term, std::variant<SimplifyTermFlags>{flags});
    }

    //! Make the given symbolic term matchable.
    auto operator()([[maybe_unused]] TermSymbol const &term, [[maybe_unused]] SimplifyTermFlags flags) const -> Result {
        return std::nullopt;
    }

    //! Make the given variable term matchable.
    auto operator()([[maybe_unused]] TermVariable const &term, [[maybe_unused]] SimplifyTermFlags flags) const
        -> Result {
        return std::nullopt;
    }

    //! Make the given format string term matchable.
    auto operator()([[maybe_unused]] TermFormatString const &term, [[maybe_unused]] SimplifyTermFlags flags) const
        -> Result {
        return std::nullopt;
    }

    //! Make the given function term matchable.
    auto operator()(TermFunction const &term, SimplifyTermFlags flags) const -> Result {
        assert(term.pool().size() == 1);
        if (term.external()) {
            // arguments of external functions are evaluated but never matched
            return std::nullopt;
        }
        return Util::transform(handle_tuple(flags, term.pool().front()),
                               // NOLINTNEXTLINE
                               [&term]<class A>(A &&args) {
                                   return term.update(
                                       a_pool = Util::make_immutable_array<ArgumentTuple>(std::forward<A>(args)));
                               });
    }

    //! Make the given tuple term matchable.
    auto operator()(TermTuple const &term, SimplifyTermFlags flags) const -> Result {
        assert(term.pool().size() == 1 && std::holds_alternative<ArgumentTuple>(term.pool().front()));
        return Util::transform(handle_tuple(flags, std::get<ArgumentTuple>(term.pool().front())),
                               // NOLINTNEXTLINE
                               [&term]<class A>(A &&args) {
                                   return term.update(a_pool = Util::make_immutable_array<TupleElement>(
                                                          ArgumentTuple{std::forward<A>(args)}));
                               });
    }

    //! Make the given absolute term matchable.
    auto operator()(TermAbs const &term, SimplifyTermFlags flags) const -> Result {
        if (!intersects(flags, SimplifyTermFlags::unfailable) &&
            intersects(flags, SimplifyTermFlags::nested_matchable)) {
            return std::nullopt;
        }
        return map_term(*ctx_, term, !intersects(flags, SimplifyTermFlags::unfailable));
    }

    //! Make the given unary term matchable.
    auto operator()(TermUnary const &term, SimplifyTermFlags flags) const -> Result {
        if (!intersects(flags, SimplifyTermFlags::unfailable) && term.op() == UnaryOperator::minus) {
            return Util::transform((*this)(term.rhs(), flags), [this, &term](auto arg) -> Term {
                // the negation of a linear term is a linear term
                if (auto lin = check_linear(arg); lin.has_value()) {
                    return linear_as_term(*ctx_, TermResultLinear{lin->term_x(), -lin->m(), -lin->n()}, false);
                }
                return term.update(a_rhs = std::move(arg));
            });
        }
        if (!intersects(flags, SimplifyTermFlags::unfailable) &&
            intersects(flags, SimplifyTermFlags::nested_matchable)) {
            return std::nullopt;
        }
        return map_term(*ctx_, term, !intersects(flags, SimplifyTermFlags::unfailable) && always_numeric(term));
    }

    //! Make the given binary term matchable.
    auto operator()(TermBinary const &term, SimplifyTermFlags flags) const -> Result {
        if (is_linear(term)) {
            // The goal here is to avoid adding additional assignments for auxiliary variables
            // that correspond to variables having a numeric value.
            if (intersects(flags, SimplifyTermFlags::unfailable)) {
                const auto &n = std::get<TermSymbol>(*term.rhs());
                const auto &mx = std::get<TermBinary>(*term.lhs());
                const auto &m = std::get<TermSymbol>(*mx.lhs());
                if (n.value().num() == 0 && m.value().num() == 1) {
                    for (auto const &[lhs, rhs] : ctx_->aux()) {
                        if (*mx.rhs() == lhs) {
                            if (always_numeric(rhs)) {
                                return mx.rhs();
                            }
                            break;
                        }
                    }
                }
            } else {
                return std::nullopt;
            }
        }
        if (!intersects(flags, SimplifyTermFlags::unfailable) &&
            intersects(flags, SimplifyTermFlags::nested_matchable)) {
            return std::nullopt;
        }
        return map_term(*ctx_, term, !intersects(flags, SimplifyTermFlags::unfailable));
    }

  private:
    RewriteContext *ctx_; //!< Context used during simplification.
};

//! Simplify literals.
//!
//! Does not return a value if the literal did not change.
class SimplifyLiteral {
  public:
    explicit SimplifyLiteral(RewriteContext &ctx) : ctx_{&ctx} {}

    //! Simplify literals dispatching based on type stored in variant.
    auto operator()(Lit const &lit, SimplifyLiteralFlags flags) const -> SimplifyResult<Lit> {
        auto size = ctx_->aux().size();
        auto res = std::visit(*this, lit, std::variant<SimplifyLiteralFlags>{flags});
        if (!res.value.has_value()) {
            // NOTE: unchanged literals cannot refer to auxiliary variables
            // introduced while simplifying them
            auto &aux = ctx_->aux();
            aux.erase(aux.begin() + static_cast<std::ptrdiff_t>(size), aux.end());
        }
        return res;
    }

    //! Simplify Boolean literals.
    //!
    //! Ensures that the literal is either true or false.
    auto operator()(LitBool const &lit, [[maybe_unused]] SimplifyLiteralFlags flags) const -> SimplifyResult<Lit> {
        auto value = (lit.sign() != Sign::once) == lit.value();
        auto state = value ? TruthValue::top : TruthValue::bot;

        if (lit.sign() != Sign::none) {
            return {state, make_constant(lit.loc(), value)};
        }
        return {state};
    }

    //! Simplify relation literals.
    //!
    //! The function ensures the following properties:
    //! (1) both sides of assignments are matchable (if parts of the terms are matchable),
    //! (2) terms in disjunctive non-binary relations cannot evaluate to empty pools.
    //! The latter is important to ensure that relations can be split into multiple rules
    //! without unintuitive side-effects.
    //!
    //! Consider the program
    //!   p(a).
    //!   2 <= 1 <= X+5 :- p(X).
    //! This is not equilavent to
    //!   p(a).
    //!   2 <= 1 :- p(X).
    //!   1 <= X+5 :- p(X).
    //! because first program is satisfiable while the second is unsatisfiable.
    //!
    //! A correct translation is
    //!   p(a).
    //!   2 <= 1 <= A | A!=X+5 :- p(X).
    //! equivalent to
    //!   p(a).
    //!   2 <= 1 :- p(X), A=X+5.
    //!   1 <= A :- p(X), A=X+5.
    //! The seemingly unnecessary assignment ensures that pools are handled correctly.
    //!
    //! A similar effect can be observed with negated relation literals in the body.
    //!
    //! Applied Simplifications:
    //!
    //!   (1) X=2<1 => false
    //!   (2) X=2>1 => X=2>1
    //!   (3) not X!=2<1 => true
    //!   (4) not X!=2>1 => not X=2>1
    //!
    //! Note that cases (1) and (2) should be fine regarding safety.
    //! Further, simplifications in cases (2) and (3) are delayed until the comparisons are unpooled.
    //!
    //! Assignments of form t=X are replaced by X=t if t is not a variable.
    //! Similarly, comparisons of form l..u rel t are replaced by t rel' l..u,
    //! which are handled by simplify_interval_.
    //!
    //! External functions on the right-hand side of assignments are preserved.
    auto operator()(LitComparison const &lit, SimplifyLiteralFlags flags) const -> SimplifyResult<Lit> {
        // whether pools are treated disjunctively or conjunctively
        bool head = intersects(flags, SimplifyLiteralFlags::head);
        // whether the elements of the relation are disjunctive or conjunctive
        // (after applying the sign)
        bool disjunctive = head != (lit.sign() == Sign::once);

        auto fixed_flags = SimplifyTermFlags::none;
        if (lit.rhs().size() > 1 && disjunctive) {
            // ensure that unpooling preserves terms that can fail
            fixed_flags = SimplifyTermFlags::matchable | SimplifyTermFlags::unfailable;
        }
        // the relation symbol that corresponds to assignment
        // (in the head it is inequality)
        auto assign = disjunctive ? Relation::not_equal : Relation::equal;

        auto get_constant = [](Term const &orig, std::optional<Term> const &res) -> std::optional<Symbol> {
            if (auto const *sym = std::get_if<TermSymbol>(res.has_value() ? &*res : &orig); sym != nullptr) {
                return sym->value();
            }
            return std::nullopt;
        };

        // the truth value of the relation literal if all (signed) comparisons are true
        auto state = lit.sign() != Sign::once ? TruthValue::top : TruthValue::bot;
        // the truth value of the literal fixed by one of the  comparisons
        auto state_fixed = lit.sign() != Sign::once ? TruthValue::bot : TruthValue::top;
        // the truth value if evaluation of a term fails
        auto state_fail = head ? TruthValue::top : TruthValue::bot;

        // simplify lhs
        auto match_flags = SimplifyTermFlags::none;
        if (lit.rhs().front().first == assign) {
            match_flags = SimplifyTermFlags::matchable | SimplifyTermFlags::nested_matchable;
        }

        // comparisons of form l..u rel t are handled as t rel' l..u
        if (lit.rhs().size() == 1 && is_interval(lit.lhs()) && !is_interval(lit.rhs().front().second)) {
            auto const &[rel, rhs] = lit.rhs().front();
            auto inv = lit.update(a_lhs = rhs, a_rhs = Util::make_vec<Guard>(Guard{flip(rel), lit.lhs()}));
            auto res = (*this)(inv, flags);
            if (!res.value.has_value()) {
                res.value = std::move(inv);
            }
            return res;
        }
        if (lit.rhs().size() == 1 && is_interval(lit.rhs().front().second)) {
            if (auto res = simplify_interval_(lit, flags, disjunctive); res.has_value()) {
                return *std::move(res);
            }
        }

        // flags that only apply to the right-hand side
        auto rhs_flags = SimplifyTermFlags::none;

        // binary assignment
        if (lit.rhs().size() == 1 && lit.rhs().front().first == assign) {
            // Note: in theory the left hand side could even be a more complex term that
            // is made machable (but not nested matchable).
            if (!is_variable(lit.lhs()) && is_variable(lit.rhs().front().second)) {
                auto inv = lit.update(a_lhs = lit.rhs().front().second,
                                      a_rhs = Util::make_vec<Guard>(Guard{assign, lit.lhs()}));
                auto res = (*this)(inv, flags);
                if (!res.value.has_value()) {
                    res.value = std::move(inv);
                }
                return res;
            }

            rhs_flags = SimplifyTermFlags::preserve_toplevel;
        }

        auto [succeeded, res_lhs] = simplify(fixed_flags | match_flags, *ctx_, lit.lhs());

        // simplify rhs
        auto res_rhs = Util::ResultVec{lit.rhs()};
        auto prev_symbol = get_constant(lit.lhs(), res_lhs);
        auto const *prev_term = &lit.lhs();
        size_t n = 0;
        for (auto const &[rel, term] : lit.rhs()) {
            ++n;
            match_flags = SimplifyTermFlags::none;
            if (rel == assign || (n < lit.rhs().size() && lit.rhs()[n].first == assign)) {
                match_flags = SimplifyTermFlags::matchable | SimplifyTermFlags::nested_matchable;
            }
            // an interval at the end of a conjunctive chain like X<Y=1..3 is
            // kept because unpooling the chain turns it into an interval
            // literal
            if (!disjunctive && lit.rhs().size() > 1 && n == lit.rhs().size() && rel == assign && is_interval(term)) {
                match_flags |= SimplifyTermFlags::preserve_toplevel;
            }
            auto [state_term, res_term] = simplify(fixed_flags | match_flags | rhs_flags, *ctx_, term);
            succeeded = succeeded && state_term;
            if (!succeeded) {
                continue;
            }
            res_rhs.update(Util::transform(res_term, [&rel](auto term) { return Guard{rel, std::move(term)}; }));
            if (state == state_fixed) {
                continue;
            }
            auto cur_symbol = get_constant(term, res_term);
            if (prev_symbol.has_value() && cur_symbol.has_value()) {
                // the truth value of the relation literal is fixed if the comparison is false
                if (!evaluate(prev_symbol.value(), rel, cur_symbol.value())) {
                    state = state_fixed;
                }
            } else if (*prev_term == term && has_unique_value(term)) {
                // a term with a unique value compares equal to itself
                if (rel != Relation::equal && rel != Relation::less_equal && rel != Relation::greater_equal) {
                    state = state_fixed;
                }
            } else {
                state = TruthValue::unknown;
            }

            prev_symbol = cur_symbol;
            prev_term = &term;
        }

        // construct result
        if (!succeeded) {
            return fixed(lit, state_fail);
        }
        auto res_sign = lit.sign() == Sign::twice ? std::make_optional(Sign::none) : std::optional<Sign>();
        auto res = lit.rewrite(a_sign = res_sign, a_lhs = std::move(res_lhs), a_rhs = std::move(res_rhs));
        if (state != TruthValue::unknown) {
            return fixed(lit, state, std::move(res));
        }
        return {TruthValue::unknown, std::move(res)};
    }

    //! Simplify symbolic literals.
    //!
    //! The function ensures the following properties:
    //! (1) the literal is matchable if the corresponding flag has been set,
    //! (2) projection is accepted if the corresponding flag has been set.
    auto operator()(LitSymbolic const &lit, SimplifyLiteralFlags flags) const -> SimplifyResult<Lit> {
        bool head = intersects(flags, SimplifyLiteralFlags::head);
        auto sub_flags = SimplifyTermFlags::none;

        if (intersects(flags, SimplifyLiteralFlags::unfailable)) {
            sub_flags |= SimplifyTermFlags::matchable | SimplifyTermFlags::unfailable;
        } else if (intersects(flags, SimplifyLiteralFlags::matchable) && lit.sign() != Sign::once) {
            sub_flags |= SimplifyTermFlags::matchable;
        }
        auto [state, res] = simplify(sub_flags, *ctx_, lit.term());
        if (!state) {
            return fixed(lit, head ? TruthValue::top : TruthValue::bot);
        }
        return {TruthValue::unknown,
                Util::transform(std::move(res), [&](auto term) { return lit.update(a_term = std::move(term)); })};
    }

  private:
    //! Replace a literal with a fixed truth value by a Boolean constant.
    //!
    //! In keep mode, literals with variables are kept in their simplified
    //! form if given and unchanged otherwise.
    template <class T>
    [[nodiscard]] auto fixed(T const &lit, TruthValue state, std::optional<T> res = std::nullopt) const
        -> SimplifyResult<Lit> {
        if (!can_remove(*ctx_, Lit{lit})) {
            return {state, std::move(res)};
        }
        return {state, make_constant(lit.loc(), state == TruthValue::top)};
    }

    //! Simplify a comparison of form t rel l..u.
    //!
    //! In the body, the comparison holds if some value of the interval
    //! satisfies the signed comparison. In the head, all values have to
    //! satisfy it, which means that the comparison holds if the negated
    //! comparison does not hold in the body. Note that head literals are
    //! negated when they are shifted into the body. Hence, it suffices to
    //! rewrite the body comparison t rel' l..u where rel' is the relation
    //! after applying the sign and the negation for head literals.
    //!
    //! The body comparison is rewritten as follows:
    //! - t = l..u is kept as is unless t is never a number,
    //! - t < l..u becomes t < u (similarly for <=),
    //! - t > l..u becomes t > l (similarly for >=), and
    //! - t != l..u becomes not l = t = u.
    //! Except for t = l..u, the interval has to be non-empty, which is
    //! checked by adding u = l..u (or l = l..u) to the auxiliary
    //! assignments. They end up in the body or condition of the literal,
    //! where they are a precondition for both the body comparison and the
    //! head comparison. In the head, the negation of the body comparison is
    //! used.
    //!
    //! The resulting comparisons without interval are simplified like
    //! written ones, so that simplifying the result again changes nothing.
    //!
    //! If the bounds are numbers, the interval is non-empty and the
    //! comparisons with the bound suffice. Then, t != l..u holds whenever t
    //! is defined because the interval contains at least two values, so it
    //! is true if t has a unique value. Furthermore, if t is a symbol, the
    //! comparison is decided.
    //!
    //! Returns nullopt if the interval simplifies to a number.
    [[nodiscard]] auto simplify_interval_(LitComparison const &lit, SimplifyLiteralFlags flags, bool disjunctive) const
        -> std::optional<SimplifyResult<Lit>> {
        bool head = intersects(flags, SimplifyLiteralFlags::head);
        auto const &[rel, rhs] = lit.rhs().front();
        auto [state_rhs, res_rhs] = simplify(SimplifyTermFlags::preserve_toplevel, *ctx_, rhs);
        auto const *dots = std::get_if<TermBinary>(res_rhs.has_value() ? &*res_rhs : &rhs);
        if (state_rhs && (dots == nullptr || !is_interval(*dots))) {
            return std::nullopt;
        }
        auto body_rel = disjunctive ? complement(rel) : rel;
        auto lhs_flags = body_rel == Relation::equal
                             ? SimplifyTermFlags::matchable | SimplifyTermFlags::nested_matchable
                             : SimplifyTermFlags::none;
        auto [state_lhs, res_lhs] = simplify(lhs_flags, *ctx_, lit.lhs());
        if (!state_rhs || !state_lhs) {
            return fixed(lit, head ? TruthValue::top : TruthValue::bot);
        }
        // the truth value of the literal given the truth value of the body comparison
        auto state = [head](bool holds) { return holds != head ? TruthValue::top : TruthValue::bot; };
        // the result for a comparison that still contains the interval
        auto keep_interval = [&lit](LitComparison res) -> SimplifyResult<Lit> {
            if (res == lit) {
                return {TruthValue::unknown};
            }
            return {TruthValue::unknown, std::move(res)};
        };
        // simplify a comparison without interval like any other comparison
        auto simplify_res = [&](LitComparison res) -> SimplifyResult<Lit> {
            auto ret = (*this)(res, flags);
            if (!ret.value.has_value()) {
                ret.value = std::move(res);
            }
            return ret;
        };
        // the literal for a binary body comparison
        auto make = [&](Term lhs, Relation rel, Term rhs) -> SimplifyResult<Lit> {
            return simplify_res(
                LitComparison{lit.loc(), Sign::none, std::move(lhs),
                              Util::make_vec<Guard>(Guard{head ? complement(rel) : rel, std::move(rhs)})});
        };
        auto lhs = res_lhs.has_value() ? *std::move(res_lhs) : lit.lhs();
        auto interval = Term{*dots};
        // the auxiliary assignment u = l..u checking that the interval is non-empty
        auto check = [&](Term const &bound) {
            auto [state_bound, res_bound] =
                simplify(SimplifyTermFlags::matchable | SimplifyTermFlags::nested_matchable, *ctx_, bound);
            assert(state_bound);
            ctx_->aux().emplace_back(std::move(res_bound).value_or(bound), interval);
        };
        auto const *lower = std::get_if<TermSymbol>(&*dots->lhs());
        auto const *upper = std::get_if<TermSymbol>(&*dots->rhs());
        auto constant = lower != nullptr && upper != nullptr;
        // NOTE: intervals that are empty or have non-numeric bounds are only
        // kept in keep mode, where they are treated like other failing terms
        // that do not fix the truth value of the literal
        if (never_numeric(*dots->lhs()) || never_numeric(*dots->rhs()) ||
            (constant && !(lower->value() < upper->value()))) {
            assert(ctx_->keep_parts());
            return keep_interval(
                lit.update(a_lhs = std::move(lhs), a_rhs = Util::make_vec<Guard>(Guard{rel, std::move(interval)})));
        }
        if (auto const *sym = std::get_if<TermSymbol>(&lhs); sym != nullptr && constant) {
            return fixed(lit, state(evaluate_interval(sym->value(), body_rel, lower->value(), upper->value())));
        }
        auto const *bound = &*dots->lhs();
        switch (body_rel) {
            case Relation::equal: {
                if (never_numeric(lhs)) {
                    return fixed(lit, state(false));
                }
                return keep_interval(LitComparison{
                    lit.loc(), Sign::none, std::move(lhs),
                    Util::make_vec<Guard>(Guard{head ? complement(body_rel) : body_rel, std::move(interval)})});
            }
            case Relation::not_equal: {
                // NOTE: an undefined left-hand side does not differ from all values
                if (constant && has_unique_value(lhs)) {
                    return fixed(lit, state(true));
                }
                if (!constant) {
                    check(*dots->rhs());
                }
                return simplify_res(LitComparison{lit.loc(), head ? Sign::none : Sign::once, *dots->lhs(),
                                                  Util::make_vec<Guard>(Guard{Relation::equal, std::move(lhs)},
                                                                        Guard{Relation::equal, *dots->rhs()})});
            }
            case Relation::less:
            case Relation::less_equal: {
                bound = &*dots->rhs();
                break;
            }
            case Relation::greater:
            case Relation::greater_equal: {
                break;
            }
        }
        if (!constant) {
            check(*bound);
        }
        return make(std::move(lhs), body_rel, *bound);
    }

    RewriteContext *ctx_; //!< Context used during simplification.
};

//! Simplify a conjunction of literals.
//!
//! In the conjunctive case empty pools evaluate disjunctively, and the result is bot.
//! In the disjunctive case empty pools evaluate conjunctively, and the result is top.
//!
//! @note The automatic extension with the aux elements makes for a somewhat awkward interface.
[[nodiscard]] auto simplify_litvec(RewriteContext &ctx, LitArray const &lits, bool conjunctive = true)
    -> SimplifyResult<std::vector<Lit>> {
    auto state_fixed = conjunctive ? TruthValue::bot : TruthValue::top;
    auto state_empty = conjunctive ? TruthValue::top : TruthValue::bot;
    auto state_lits = state_empty;
    // whether the literals are kept although their truth value is fixed
    auto keep = false;
    auto res_lits = Util::ResultVec{lits};
    for (auto const &lit : lits) {
        auto [state, value] =
            simplify(conjunctive ? SimplifyLiteralFlags::matchable : SimplifyLiteralFlags::head, ctx, lit);
        if (state_lits == state_fixed && !keep) {
            continue;
        }
        if (state == state_fixed && state_lits != state_fixed) {
            state_lits = state_fixed;
            if (can_remove(ctx, lits)) {
                if (lits.size() != 1 || value.has_value()) {
                    res_lits.replace_all(Util::make_vec<Lit>(std::move(value).value_or(lit)));
                } else {
                    res_lits.keep();
                }
                continue;
            }
            keep = true;
        }
        // NOTE: the simplified literal decides because it is what a later
        // simplification sees
        if (state == state_empty && can_remove(ctx, value.has_value() ? *value : lit)) {
            res_lits.remove();
            continue;
        }
        if (state == TruthValue::unknown && state_lits != state_fixed) {
            state_lits = TruthValue::unknown;
        }
        res_lits.update(std::move(value));
    }
    // NOTE: in keep mode, kept parts can refer to auxiliary variables
    if (state_lits != state_fixed || ctx.keep_parts()) {
        // NOTE: auxiliary assignments can fail
        if (state_lits == state_empty && !ctx.aux().empty()) {
            state_lits = TruthValue::unknown;
        }
        extend(res_lits, ctx.aux(), conjunctive);
    }
    return {state_lits, std::move(res_lits).as_optional()};
}

//! Simplify a conditional literal.
//!
//! In case the truth value of the conditional literal is fixed,
//! the resulting literal has an empty condtion and its literal is a Boolean literal.
//!
//!
//! Example for the head (not conjunctive):
//! - pools have to be evaluated disjunctively in conclusions
//!   to see this, we have a look at the example below
//! - p((X;A+B),Z): q(Z) :- r.                      % 1
//!   - (p(X,Z) | p(A+B,Z)): q(Z) :- r.             % 1.1
//!     - p(X,Z) : q(Z); p(Y,Z): q(Z), Y=A+B :- r.  % 1.1.1
//! - case: A+B is undefined
//!   - p(X,Z) : q(Z) :- r.
//!   - this is the same as obtained from 1.1.1
//!
//! Example for the body (conjunctive):
//! - pools have to be evaluated conjunctively in conclusions
//!   to see this, we have a look at the example below
//! - p :- q((X;A+B),Z): r.                        % 1
//!   - p :- (q(X,Z) & q(A+B,Z)): r(Z).            % 1.1
//!     - p :- q(X,Z): r(Z); q(Y,Z): r(Z), Y=A+B.  % 1.1.1
//! - case: A+B is undefined
//!   - p :- q(X,Z): r(Z).
//!   - this is the same as obtained from 1.1.1
[[nodiscard]] auto simplify_condlit(RewriteContext &ctx, CondLit const &lit, bool conjunctive)
    -> SimplifyResult<CondLit> {
    auto guard = ctx.push();
    // NOTE: conclusions of conjunctive literals are matched against their
    // domain when the literal is recursive, so they have to be matchable,
    // while failing terms make them true like in the head
    auto [state_lit, res_lit] = simplify(conjunctive ? SimplifyLiteralFlags::head | SimplifyLiteralFlags::matchable
                                                     : SimplifyLiteralFlags::matchable,
                                         ctx, lit.lit());
    auto [state_cond, res_cond] = simplify_litvec(ctx, lit.cond());

    auto state_fixed = conjunctive ? TruthValue::top : TruthValue::bot;
    auto state = TruthValue::unknown;

    // elements of *junctions can be removed if their conclusion is neutral
    if (state_lit == state_fixed) {
        // ensure result: "#true/#false:"
        if (!lit.cond().empty() && can_remove(ctx, lit.cond())) {
            res_cond = std::vector<Lit>{};
        }
        state = state_fixed;
    }
    // elements of *junctions can be removed if their condition is false
    else if (state_cond == TruthValue::bot) {
        // ensure result: ":#false"
        if (can_remove(ctx, lit.lit())) {
            res_lit = LitBool{lit.loc(), Sign::none, conjunctive};
        }
        state = state_fixed;
    } else if (state_cond == TruthValue::top && state_lit != TruthValue::unknown) {
        state = state_lit;
    }

    return {state, lit.rewrite(a_lit = std::move(res_lit), a_cond = std::move(res_cond))};
}

//! Simplify the left guard of an aggregate.
[[nodiscard]] auto simplify_guard(RewriteContext &ctx, LGuard const &guard, bool matchable)
    -> Util::ResultState<LGuard::value_type> {
    if (guard.has_value()) {
        auto [state, res] =
            simplify(matchable ? SimplifyTermFlags::matchable : SimplifyTermFlags::none, ctx, guard->first);
        return {state, Util::transform(std::move(res),
                                       // NOLINTNEXTLINE
                                       [&guard]<class T>(T &&term) {
                                           return LGuard::value_type{std::forward<T>(term), guard->second};
                                       })};
    }
    return {true};
}

//! Simplify the right guard of an aggregate.
[[nodiscard]] auto simplify_guard(RewriteContext &ctx, RGuard const &guard, bool matchable)
    -> Util::ResultState<RGuard::value_type> {
    if (guard.has_value()) {
        auto [state, res] =
            simplify(matchable ? SimplifyTermFlags::matchable : SimplifyTermFlags::none, ctx, guard->second);
        return {state, Util::transform(std::move(res),
                                       // NOLINTNEXTLINE
                                       [&guard]<class T>(T &&term) {
                                           return RGuard::value_type{guard->first, std::forward<T>(term)};
                                       })};
    }
    return {true};
}

//! Simplify a head aggregate element.
[[nodiscard]] auto simplify_element(RewriteContext &ctx, HdLitAggregateElement const &elem)
    -> SimplifyResult<HdLitAggregateElement> {
    auto guard = ctx.push();
    auto [state_tuple, res_tuple] = simplify_termvec(ctx, elem.tuple());
    auto [state_lit, res_lit] = simplify(SimplifyLiteralFlags::none, ctx, elem.lit());
    auto [state_cond, res_cond] = simplify_litvec(ctx, elem.cond());

    if (!state_tuple) {
        state_cond = TruthValue::bot;
    }

    auto state_elem = TruthValue::unknown;
    if (state_lit == TruthValue::top && state_cond == TruthValue::top) {
        auto const &tuple = res_tuple ? *res_tuple : elem.tuple();
        state_elem = all_symbol(tuple) ? TruthValue::top : TruthValue::unknown;
        if (!elem.cond().empty() && can_remove(ctx, elem.cond())) {
            res_cond = std::vector<Lit>{};
        }
    }
    if (state_lit == TruthValue::bot || state_cond == TruthValue::bot) {
        state_elem = TruthValue::bot;
        if (can_remove(ctx, elem)) {
            if (!elem.tuple().empty()) {
                res_tuple = TermArray{};
            }
            if (!elem.cond().empty()) {
                res_cond = std::vector<Lit>{};
            }
            if (state_lit != TruthValue::bot) {
                res_lit = LitBool{location(elem.lit()), Sign::none, false};
            }
        }
    }
    auto const *rel_lit = std::get_if<LitComparison>(res_lit ? &*res_lit : &elem.lit());
    if (rel_lit != nullptr && state_elem != TruthValue::bot) {
        if (!res_cond.has_value()) {
            res_cond.emplace(elem.cond().begin(), elem.cond().end());
        }
        res_cond->emplace_back(std::move(res_lit).value_or(elem.lit()));
        res_lit = make_constant(location(elem.lit()), true);
    }
    return {state_elem,
            elem.rewrite(a_tuple = std::move(res_tuple), a_lit = std::move(res_lit), a_cond = std::move(res_cond))};
}

//! Simplify a body aggregate element.
[[nodiscard]] auto simplify_element(RewriteContext &ctx, BdLitAggregateElement const &elem)
    -> SimplifyResult<BdLitAggregateElement> {
    auto guard = ctx.push();
    auto [state_tuple, res_tuple] = simplify_termvec(ctx, elem.tuple());
    auto [state_cond, res_cond] = simplify_litvec(ctx, elem.cond());

    if (!state_tuple) {
        state_cond = TruthValue::bot;
    }

    auto state_elem = TruthValue::unknown;
    if (state_cond == TruthValue::top) {
        auto const &tuple = res_tuple ? *res_tuple : elem.tuple();
        state_elem = all_symbol(tuple) ? TruthValue::top : TruthValue::unknown;
        if (!elem.cond().empty() && can_remove(ctx, elem.cond())) {
            res_cond = std::vector<Lit>{};
        }
    }
    if (state_cond == TruthValue::bot) {
        state_elem = TruthValue::bot;
        if (!elem.tuple().empty() && can_remove(ctx, elem.tuple())) {
            res_tuple = TermArray{};
        }
    }
    return {state_elem, elem.rewrite(a_tuple = std::move(res_tuple), a_cond = std::move(res_cond))};
}

//! Get the neutral value of the given aggregate.
//!
//! This correponds to the aggregate function applied to the empty set.
auto neutral_value(AggregateFunction fun) -> std::variant<Number, Symbol> {
    switch (fun) {
        case AggregateFunction::sum:
        case AggregateFunction::sump:
        case AggregateFunction::count: {
            return Number{0};
        }
        case AggregateFunction::min: {
            return SymbolStore::sup();
        }
        case AggregateFunction::max: {
            return SymbolStore::inf();
        }
    }
    Util::unreachable();
}

//! Get the weight of a tuple (if it has one).
auto value(TermArray const &tuple) -> std::optional<Symbol> {
    if (!tuple.empty()) {
        return std::get<TermSymbol>(tuple.front()).value();
    }
    return std::nullopt;
}

//! Get the weight of a tuple as a number (zero if it has none).
auto weight(TermArray const &tuple) -> Number const & {
    if (!tuple.empty()) {
        auto const &sym = std::get<TermSymbol>(tuple.front());
        if (sym.value().type() == SymbolType::number) {
            return sym.value().num();
        }
    }
    static auto zero = Number{0};
    return zero;
}

//! Accumulate the given symbol to res.
//!
//! For count aggregates this should simply be one.
void accumulate(AggregateFunction fun, TermArray const &tuple, std::variant<Number, Symbol> &res) {
    switch (fun) {
        case AggregateFunction::sum: {
            std::get<Number>(res) += weight(tuple);
            break;
        }
        case AggregateFunction::sump: {
            auto const &val = weight(tuple);
            if (val >= 0) {
                std::get<Number>(res) += val;
            }
            break;
        }
        case AggregateFunction::count: {
            std::get<Number>(res) += Number(1);
            break;
        }
        case AggregateFunction::min: {
            auto val = value(tuple);
            if (val.has_value() && *val < std::get<Symbol>(res)) {
                res = *val;
            }
            break;
        }
        case AggregateFunction::max: {
            auto val = value(tuple);
            if (val.has_value() && *val > std::get<Symbol>(res)) {
                res = *val;
            }
            break;
        }
    }
}

//! The result of checking the weight of a tuple.
enum class TupleCheck : uint8_t {
    invalid,  //!< the aggregate function is undefined for the weight
    neutral,  //!< the weight does not change the aggregate value
    relevant, //!< the weight might change the aggregate value
};

//! Check the weight of the given tuple for the aggregate function.
[[nodiscard]] auto check_tuple(AggregateFunction fun, TermArray const &tuple) -> TupleCheck {
    if (fun == AggregateFunction::count) {
        return TupleCheck::relevant;
    }
    if (tuple.empty()) {
        return TupleCheck::invalid;
    }
    auto const &weight = tuple.front();
    auto const *sym = std::get_if<TermSymbol>(&weight);
    if (sym == nullptr) {
        auto numeric = fun == AggregateFunction::min || fun == AggregateFunction::max || !never_numeric(weight);
        return numeric ? TupleCheck::relevant : TupleCheck::invalid;
    }
    if (sym->value() == neutral_val(fun)) {
        return TupleCheck::neutral;
    }
    if (fun == AggregateFunction::min || fun == AggregateFunction::max) {
        return TupleCheck::relevant;
    }
    auto valid =
        sym->value().type() == SymbolType::number && (fun == AggregateFunction::sum || sym->value().num() >= 0);
    return valid ? TupleCheck::relevant : TupleCheck::invalid;
}

//! Shortcut for head/body aggregates.
template <bool head> using HBAggregate = std::conditional_t<head, HdLitAggregate, BdLitAggregate>;
//! Shortcut for head/body literals.
template <bool head> using HBLiteral = std::conditional_t<head, HdLit, BdLit>;
//! Shortcut for simple head/body literals.
template <bool head> using SimpleHBLiteral = std::conditional_t<head, HdLitSimple, BdLitSimple>;

//! Check if the given relation forms an assignment together with the aggregate.
template <bool head> [[nodiscard]] auto is_assignment(HBAggregate<head> const &lit, Relation rel) -> bool {
    if constexpr (!head) {
        return lit.sign() == Sign::once ? rel == Relation::not_equal : rel == Relation::equal;
    }
    return false;
}

//! Simplify a head or body aggregate.
template <bool head>
[[nodiscard]] auto simplify_aggregate(RewriteContext &ctx, HBAggregate<head> const &lit)
    -> SimplifyResult<HBLiteral<head>> {
    auto const &lit_lhs = lit.lhs();
    auto const &lit_rhs = lit.rhs();
    auto [state_lhs, res_lhs] = simplify_guard(ctx, lit_lhs, lit_lhs && is_assignment<head>(lit, lit_lhs->second));
    auto [state_rhs, res_rhs] = simplify_guard(ctx, lit_rhs, lit_rhs && is_assignment<head>(lit, lit_rhs->first));
    auto res_elems = Util::ResultVec{lit.elems()};
    bool constant = true;
    auto value = neutral_value(lit.fun());
    auto tuples = Util::unordered_set<TermArray>{};
    for (auto const &elem : lit.elems()) {
        auto [state_elem, res_elem] = simplify_element(ctx, elem);
        auto const &tuple = (res_elem ? *res_elem : elem).tuple();
        // NOTE: elements with neutral weights are dropped from body
        // aggregates but kept in head aggregates, where their heads can still
        // be chosen
        auto check = check_tuple(lit.fun(), tuple);
        if (state_elem == TruthValue::bot || check == TupleCheck::invalid || (!head && check == TupleCheck::neutral)) {
            if (state_elem != TruthValue::bot && check == TupleCheck::invalid && !ctx.keep_parts()) {
                CLINGO_REPORT_LOC(ctx.logger(), info_operation_undefined, elem.loc())
                    << "aggregate function undefined for tuple:\n"
                    << "  " << elem << "\n";
            }
            if (can_remove(ctx, elem)) {
                res_elems.remove();
            } else {
                res_elems.update(std::move(res_elem));
            }
            continue;
        }
        if (state_elem == TruthValue::unknown) {
            constant = false;
        } else if (tuples.emplace(tuple).second) {
            accumulate(lit.fun(), tuple, value);
        }
        res_elems.update(std::move(res_elem));
    }
    if (!state_lhs || !state_rhs) {
        auto state = head ? TruthValue::top : TruthValue::bot;
        if (!can_remove(ctx, HBLiteral<head>{lit})) {
            return {state};
        }
        return {state, SimpleHBLiteral<head>{make_constant(location(lit), head)}};
    }
    // Note: value also gives a lower bound for the aggregate, which could be used to detect true/false aggregates
    // (unlikely to be relevant in practice)
    if constexpr (!head) {
        // an aggregate without guards is true
        if (!lit_lhs && !lit_rhs) {
            auto truth = lit.sign() != Sign::once;
            auto state = truth ? TruthValue::top : TruthValue::bot;
            if (!can_remove(ctx, HBLiteral<head>{lit})) {
                return {state};
            }
            return {state, SimpleHBLiteral<head>{make_constant(lit.loc(), truth)}};
        }
    }
    if (constant && can_remove(ctx, res_elems.value())) {
        auto sign = Sign::none;
        if constexpr (head) {
            if (!lit_lhs && !lit_rhs) {
                return {TruthValue::top, SimpleHBLiteral<head>{make_constant(lit.loc(), true)}};
            }
        } else {
            sign = lit.sign();
        }
        auto lhs = Term{TermSymbol{
            lit.loc(),
            std::visit(
                [&ctx]<class T>(T value) {
                    if constexpr (std::is_same_v<T, Number>) {
                        return ctx.store().num_ref(std::move(value));
                    }
                    if constexpr (std::is_same_v<T, Symbol>) {
                        return value;
                    }
                },
                std::move(value)),
        }};
        auto guards = std::vector<Guard>{};
        if (lit_lhs) {
            guards.emplace_back(lit_lhs->second, std::move(lhs));
            lhs = Util::transform(std::move(res_lhs), [](auto guard) {
                      return std::move(guard).first;
                  }).value_or(lit_lhs->first);
        }
        if (lit_rhs) {
            guards.emplace_back(lit_rhs->first, Util::transform(std::move(res_rhs), [](auto guard) {
                                                    return std::move(guard).second;
                                                }).value_or(lit_rhs->second));
        }
        auto rel_lit = SimpleHBLiteral<head>{LitComparison{lit.loc(), sign, std::move(lhs), std::move(guards)}};
        auto [state_lit, res_lit] = simplify(ctx, rel_lit);
        // NOTE: only a remaining comparison is new information for bounds
        if (state_lit == TruthValue::unknown) {
            ctx.set_aggregate_evaluated();
        }
        return {state_lit, std::move(res_lit).value_or(std::move(rel_lit))};
    }
    return {
        TruthValue::unknown,
        lit.rewrite(a_lhs = std::move(res_lhs), a_elems = std::move(res_elems), a_rhs = std::move(res_rhs)),
    };
}

//! Simplify a theory atom element.
[[nodiscard]] auto simplify_element(RewriteContext &ctx, TheoryElement const &elem) -> SimplifyResult<TheoryElement> {
    auto guard = ctx.push();
    auto res_tuple = std::optional<TheoryTermArray>{};
    auto [state_cond, res_cond] = simplify_litvec(ctx, elem.cond());

    auto state_elem = TruthValue::unknown;
    if (state_cond == TruthValue::top && !elem.cond().empty() && can_remove(ctx, elem.cond())) {
        res_cond = std::vector<Lit>{};
    }
    if (state_cond == TruthValue::bot) {
        state_elem = TruthValue::bot;
        if (!elem.tuple().empty() && can_remove(ctx, elem.tuple())) {
            res_tuple = TheoryTermArray{};
        }
    }
    return {state_elem, elem.rewrite(a_tuple = std::move(res_tuple), a_cond = std::move(res_cond))};
}

//! Simplify a theory atom.
template <bool HasSign>
auto simplify_theory_atom(RewriteContext &ctx, TheoryAtom<HasSign> const &lit) -> SimplifyResult<HBLiteral<!HasSign>> {
    constexpr auto head = !HasSign;
    auto [state_name, res_name] = simplify(SimplifyTermFlags::none, ctx, lit.name());
    auto res_elems = Util::ResultVec{lit.elems()};
    for (auto const &elem : lit.elems()) {
        auto [state_elem, res_elem] = simplify_element(ctx, elem);
        if (state_elem == TruthValue::bot && can_remove(ctx, elem)) {
            res_elems.remove();
            continue;
        }
        res_elems.update(std::move(res_elem));
    }
    if (!state_name) {
        auto state = head ? TruthValue::top : TruthValue::bot;
        if (!can_remove(ctx, HBLiteral<head>{lit})) {
            return {state};
        }
        return {state, SimpleHBLiteral<head>{make_constant(location(lit), head)}};
    }
    return {TruthValue::unknown, lit.rewrite(a_name = std::move(res_name), a_elems = std::move(res_elems))};
}

//! Simplify head literals.
class SimplifyHeadLiteral {
  public:
    explicit SimplifyHeadLiteral(RewriteContext &ctx) : ctx_{&ctx} {}

    auto operator()(auto const &lit) const -> SimplifyResult<HdLit> = delete;

    auto operator()(HdLit const &lit) const -> SimplifyResult<HdLit> { return std::visit(*this, lit); }

    auto operator()(HdLitSimple const &lit) const -> SimplifyResult<HdLit> {
        auto [state, res] = simplify(SimplifyLiteralFlags::head, *ctx_, lit.lit());
        return {state, Util::transform(std::move(res), [](auto res) { return HdLitSimple{std::move(res)}; })};
    }

    auto operator()(HdLitDisjunction const &lit) const -> SimplifyResult<HdLit> {
        auto state_fixed = TruthValue::top;
        auto state_empty = TruthValue::bot;
        auto state_elems = state_empty;
        // whether elements are kept although their truth value is fixed
        auto keep = false;

        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            std::visit(
                [&, this]<class T>(T const &elem) {
                    auto [state, res_elem] = [&, this] {
                        if constexpr (std::is_same_v<T, CondLit>) {
                            return simplify_condlit(*ctx_, elem, false);
                        } else {
                            return simplify(SimplifyLiteralFlags::head, *ctx_, elem);
                        }
                    }();
                    if (state_elems == state_fixed && !keep) {
                        return;
                    }
                    // NOTE: the elements are discarded if the state is fixed
                    if (state == state_fixed && state_elems != state_fixed) {
                        state_elems = state_fixed;
                        if (can_remove(*ctx_, HdLit{lit})) {
                            return;
                        }
                        keep = true;
                    }
                    if (state == state_empty) {
                        if (can_remove(*ctx_, elem)) {
                            res_elems.remove();
                            return;
                        }
                        keep = true;
                    } else if (state == TruthValue::unknown && state_elems != state_fixed) {
                        state_elems = TruthValue::unknown;
                    }
                    res_elems.update(std::move(res_elem));
                },
                elem);
        }
        if (state_elems != TruthValue::unknown && !keep) {
            return {state_elems, HdLitSimple{make_constant(lit.loc(), state_elems == TruthValue::top)}};
        }
        return {state_elems, Util::transform(std::move(res_elems).as_optional(),
                                             [&lit](auto elems) { return lit.update(a_elems = std::move(elems)); })};
    }
    auto operator()([[maybe_unused]] HdLitSetAggregate const &lit) const -> SimplifyResult<HdLit> {
        throw std::runtime_error("set aggregates must be unpooled before simplifying");
    }

    auto operator()(HdLitAggregate const &lit) const -> SimplifyResult<HdLit> {
        return simplify_aggregate<true>(*ctx_, lit);
    }

    auto operator()(HdLitTheoryAtom const &lit) const -> SimplifyResult<HdLit> {
        return simplify_theory_atom(*ctx_, lit);
    }

  private:
    RewriteContext *ctx_;
};

//! Simplify body literals.
class SimplifyBodyLiteral {
  public:
    explicit SimplifyBodyLiteral(RewriteContext &ctx) : ctx_{&ctx} {}

    auto operator()(auto const &lit) const = delete;

    auto operator()(BdLit const &lit) const -> SimplifyResult<BdLit> { return std::visit(*this, lit); }

    auto operator()(BdLitSimple const &lit) const -> SimplifyResult<BdLit> {
        auto [state, res] = simplify(SimplifyLiteralFlags::matchable, *ctx_, lit.lit());
        return {state, Util::transform(std::move(res), [](auto res) { return BdLitSimple{std::move(res)}; })};
    }

    auto operator()(BdLitConjunction const &lit) const -> SimplifyResult<BdLit> {
        return simplify_condlit(*ctx_, lit.lit(), true);
    }

    auto operator()([[maybe_unused]] BdLitSetAggregate const &lit) const -> SimplifyResult<BdLit> {
        throw std::runtime_error("set aggregates must be unpooled before simplifying");
    }

    auto operator()(BdLitAggregate const &lit) const -> SimplifyResult<BdLit> {
        return simplify_aggregate<false>(*ctx_, lit);
    }

    auto operator()(BdLitSort const &lit) const -> SimplifyResult<BdLit> {
        auto [state_lhs, res_lhs] = simplify(SimplifyTermFlags::none, *ctx_, lit.lhs());
        if (!state_lhs || lit.elems().empty()) {
            if (!can_remove(*ctx_, BdLit{lit})) {
                return {TruthValue::bot};
            }
            return {TruthValue::bot, BdLitSimple{make_constant(lit.loc(), false)}};
        }
        auto res_elems = Util::ResultVec{lit.elems()};
        for (auto const &elem : lit.elems()) {
            auto [state_elem, res_elem] = simplify_element(*ctx_, elem);
            if (state_elem == TruthValue::bot && can_remove(*ctx_, elem)) {
                res_elems.remove();
            } else {
                res_elems.update(std::move(res_elem));
            }
        }
        auto elems = std::move(res_elems).as_optional();
        if (elems && elems->empty()) {
            if (!can_remove(*ctx_, BdLit{lit})) {
                return {TruthValue::bot};
            }
            return {TruthValue::bot, BdLitSimple{make_constant(lit.loc(), false)}};
        }
        return {TruthValue::unknown, lit.rewrite(a_lhs = std::move(res_lhs), a_elems = std::move(elems))};
    }

    auto operator()(BdLitTheoryAtom const &lit) const -> SimplifyResult<BdLit> {
        return simplify_theory_atom(*ctx_, lit);
    }

  private:
    RewriteContext *ctx_;
};

//! Simplify a vector of body literals.
[[nodiscard]] auto simplify_body(RewriteContext &ctx, BdLitArray const &body) -> SimplifyResult<BdLitArray> {
    auto res_body = Util::ResultVec{body};
    auto state_body = TruthValue::top;
    // whether the literals are kept although the body is false
    auto keep = false;
    for (auto const &lit : body) {
        auto [state_lit, res_lit] = simplify(ctx, lit);
        // ensure that all literals are processed to emit all messages
        if (state_body == TruthValue::bot && !keep) {
            continue;
        }
        // NOTE: the simplified literal decides because it is what a later
        // simplification sees
        if (state_lit == TruthValue::top && can_remove(ctx, res_lit.has_value() ? *res_lit : lit)) {
            res_body.remove();
        } else {
            res_body.update(std::move(res_lit));
        }
        if (state_lit == TruthValue::bot && state_body != TruthValue::bot) {
            state_body = TruthValue::bot;
            if (!can_remove(ctx, body)) {
                keep = true;
            } else if (body.size() != 1) {
                res_body.replace_all(Util::make_vec<BdLit>(BdLitSimple{LitBool{location(lit), Sign::none, false}}));
            }
        } else if (state_lit == TruthValue::unknown && state_body != TruthValue::bot) {
            state_body = TruthValue::unknown;
        }
    }
    // NOTE: in keep mode, kept parts can refer to auxiliary variables
    if (state_body != TruthValue::bot || ctx.keep_parts()) {
        // NOTE: auxiliary assignments can fail
        if (state_body == TruthValue::top && !ctx.aux().empty()) {
            state_body = TruthValue::unknown;
        }
        extend(res_body, ctx.aux());
    }
    return {state_body, std::move(res_body).as_optional()};
}

//! Simplify statements.
class SimplifyStatement {
  public:
    explicit SimplifyStatement(RewriteContext &ctx) : ctx_{&ctx} {}

    auto operator()(Stm const &stm) const -> SimplifyResult<Stm> { return std::visit(*this, stm); }

    auto operator()(StmRule const &stm) const -> SimplifyResult<Stm> {
        auto [state_head, res_head] = simplify(*ctx_, stm.head());
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto state = TruthValue::unknown;
        if (state_head == TruthValue::top || state_body == TruthValue::bot) {
            if (!stm.body().empty() && can_remove(*ctx_, Stm{stm})) {
                res_head = make_constant(location(stm.head()), true);
                res_body = BdLitArray{};
            }
            state = TruthValue::top;
        } else if (state_head == TruthValue::bot && state_body == TruthValue::top) {
            state = TruthValue::bot;
        }
        return {state, stm.rewrite(a_head = std::move(res_head), a_body = std::move(res_body))};
    }

    auto operator()([[maybe_unused]] StmOptimize const &stm) const -> SimplifyResult<Stm> {
        throw std::runtime_error("optimize statements must be unpooled first");
    }

    auto operator()(StmWeakConstraint const &stm) const -> SimplifyResult<Stm> {
        auto const &tuple = stm.tuple();
        auto const &prio = tuple.prio();
        auto [state_weight, res_weight] = simplify(SimplifyTermFlags::none, *ctx_, tuple.weight());
        auto [state_prio, res_prio] = prio ? simplify(SimplifyTermFlags::none, *ctx_, *prio) : SimplifyTermResult{true};
        auto [state_terms, res_terms] = simplify_termvec(*ctx_, tuple.terms());
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto removed = !state_weight || state_body == TruthValue::bot || !state_prio || !state_terms;
        if (removed && can_remove(*ctx_, Stm{stm})) {
            return {TruthValue::top, StmRule{stm.loc(), make_constant(location(stm), true), {}}};
        }
        auto res_tuple = tuple.rewrite(a_weight = std::move(res_weight), a_prio = std::move(res_prio),
                                       a_terms = std::move(res_terms));
        return {removed ? TruthValue::top : TruthValue::unknown,
                stm.rewrite(a_body = std::move(res_body), a_tuple = std::move(res_tuple))};
    }

    auto operator()(StmShow const &stm) const -> SimplifyResult<Stm> {
        auto [state_term, res_term] = simplify(SimplifyTermFlags::none, *ctx_, stm.term());
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto removed = !state_term || state_body == TruthValue::bot;
        if (removed && can_remove(*ctx_, Stm{stm})) {
            return {TruthValue::top, StmRule{stm.loc(), make_constant(location(stm.term()), true), {}}};
        }
        return {removed ? TruthValue::top : TruthValue::unknown,
                stm.rewrite(a_term = std::move(res_term), a_body = std::move(res_body))};
    }

    auto operator()(StmProject const &stm) const -> SimplifyResult<Stm> {
        auto [state_atom, res_atom] = simplify(SimplifyTermFlags::matchable, *ctx_, stm.atom());
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto removed = !state_atom || state_body == TruthValue::bot;
        if (removed && can_remove(*ctx_, Stm{stm})) {
            return {TruthValue::top, StmRule{stm.loc(), make_constant(location(stm.atom()), true), {}}};
        }
        return {removed ? TruthValue::top : TruthValue::unknown,
                stm.rewrite(a_atom = std::move(res_atom), a_body = std::move(res_body))};
    }

    auto operator()(StmExternal const &stm) const -> SimplifyResult<Stm> {
        auto [state_atom, res_atom] = simplify(SimplifyTermFlags::matchable, *ctx_, stm.atom());
        auto const &type = stm.type();
        auto [state_type, res_type] =
            type ? simplify(SimplifyTermFlags::matchable, *ctx_, *type) : SimplifyTermResult{true};
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto removed = !state_atom || !state_type || state_body == TruthValue::bot;
        if (removed && can_remove(*ctx_, Stm{stm})) {
            return {TruthValue::top, StmRule{stm.loc(), make_constant(location(stm.atom()), true), {}}};
        }
        return {removed ? TruthValue::top : TruthValue::unknown,
                stm.rewrite(a_atom = std::move(res_atom), a_body = std::move(res_body), a_type = std::move(res_type))};
    }

    auto operator()(StmEdge const &stm) const -> SimplifyResult<Stm> {
        if (stm.edges().size() != 1) {
            throw std::runtime_error("edge directives must be unpooled before simplifying");
        }
        auto edge = stm.edges().front();
        auto [state_src, res_src] = simplify(SimplifyTermFlags::none, *ctx_, edge.src());
        auto [state_dst, res_dst] = simplify(SimplifyTermFlags::none, *ctx_, edge.dst());
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto removed = !state_src || !state_dst || state_body == TruthValue::bot;
        if (removed && can_remove(*ctx_, Stm{stm})) {
            return {TruthValue::top, StmRule{stm.loc(), make_constant(stm.loc(), true), {}}};
        }
        auto res_edge = edge.rewrite(a_src = std::move(res_src), a_dst = std::move(res_dst));
        auto res_edges =
            Util::transform(std::move(res_edge), [](auto edge) { return Util::make_vec<Edge>(std::move(edge)); });
        return {removed ? TruthValue::top : TruthValue::unknown,
                stm.rewrite(a_edges = std::move(res_edges), a_body = std::move(res_body))};
    }

    auto operator()(StmHeuristic const &stm) const -> SimplifyResult<Stm> {
        auto const &prio = stm.prio();
        auto [state_atom, res_atom] = simplify(SimplifyTermFlags::matchable, *ctx_, stm.atom());
        auto [state_type, res_type] = simplify(SimplifyTermFlags::none, *ctx_, stm.type());
        auto [state_weight, res_weight] = simplify(SimplifyTermFlags::none, *ctx_, stm.weight());
        auto [state_prio, res_prio] = prio ? simplify(SimplifyTermFlags::none, *ctx_, *prio) : SimplifyTermResult{true};
        auto [state_body, res_body] = simplify_body(*ctx_, stm.body());
        auto removed = !state_atom || !state_type || !state_weight || !state_prio || state_body == TruthValue::bot;
        if (removed && can_remove(*ctx_, Stm{stm})) {
            return {TruthValue::top, StmRule{stm.loc(), make_constant(stm.loc(), true), {}}};
        }
        return {removed ? TruthValue::top : TruthValue::unknown,
                stm.rewrite(a_atom = std::move(res_atom), a_body = std::move(res_body),
                            a_weight = std::move(res_weight), a_prio = std::move(res_prio),
                            a_type = std::move(res_type))};
    }

    template <class T> auto operator()([[maybe_unused]] T const &stm) const -> SimplifyResult<Stm> {
        static_assert(Util::is_among<T, StmTheory, StmShowNothing, StmShowSig, StmProjectSig, StmDefined, StmScript,
                                     StmInclude, StmProgram, StmConst, StmParts, StmComment>);
        return {TruthValue::unknown};
    }

  private:
    RewriteContext *ctx_;
};

} // namespace

[[nodiscard]] auto simplify(SimplifyTermFlags flags, RewriteContext &ctx, Term const &term) -> SimplifyTermResult {
    auto make_matchable = [&](auto &&target, bool self = true) -> SimplifyTermResult {
        if (intersects(flags, SimplifyTermFlags::matchable)) {
            if (auto ret = MakeMatchableTerm{ctx}(target, flags); ret.has_value()) {
                return {true, std::move(ret)};
            }
        }
        if (self && target != term) {
            return {true, std::forward<decltype(target)>(target)};
        }
        return {true};
    };
    return std::visit(
        [&]<class T>(T res) -> SimplifyTermResult {
            if constexpr (std::is_same_v<T, TermResultFail>) {
                return {false};
            }
            if constexpr (std::is_same_v<T, TermResultUnchanged>) {
                return make_matchable(term, false);
            }
            if constexpr (std::is_same_v<T, TermResultSymbol>) {
                auto sym = Term{TermSymbol{location(term), res}};
                if (sym != term) {
                    return {true, std::move(sym)};
                }
                return {true};
            }
            if constexpr (std::is_same_v<T, TermResultChanged>) {
                return make_matchable(res.term);
            }
            if constexpr (std::is_same_v<T, TermResultLinear>) {
                return make_matchable(linear_as_term(ctx, std::move(res), false));
            }
        },
        SimplifyTerm{ctx}(term, flags));
}

[[nodiscard]] auto simplify(SimplifyLiteralFlags flags, RewriteContext &ctx, Lit const &lit) -> SimplifyResult<Lit> {
    return SimplifyLiteral{ctx}(lit, flags);
}

[[nodiscard]] auto simplify(RewriteContext &ctx, HdLit const &lit) -> SimplifyResult<HdLit> {
    return SimplifyHeadLiteral{ctx}(lit);
}

[[nodiscard]] auto simplify(RewriteContext &ctx, BdLit const &lit) -> SimplifyResult<BdLit> {
    return SimplifyBodyLiteral{ctx}(lit);
}

[[nodiscard]] auto simplify(RewriteContext &ctx, Stm const &stm) -> SimplifyResult<Stm> {
    auto guard = ctx.push();
    return SimplifyStatement{ctx}(stm);
}

} // namespace CppClingo::Input
