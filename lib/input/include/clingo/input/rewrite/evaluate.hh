#pragma once

#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>
#include <clingo/input/term.hh>

#include <clingo/core/fstring.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/unordered_map.hh>

namespace CppClingo::Input {

//! @addtogroup input_evaluate
//! @{

//! Evaluate a format string.
//!
//! The given function evaluates the terms of the fields to symbols. The
//! evaluation fails if one of these evaluations fails or a symbol cannot be
//! formatted according to the specification of its field.
template <class F>
[[nodiscard]] auto evaluate_format(SymbolStore &store, TermFormatString const &term, F const &eval)
    -> std::optional<Symbol> {
    auto buf = FormatBuffer{};
    for (auto const &field : term.elems()) {
        if (auto const *lit = std::get_if<FormatFieldLiteral>(&field); lit != nullptr) {
            buf.append(lit->value().view());
            continue;
        }
        auto const &expr = std::get<FormatFieldExpression>(field);
        auto val = std::invoke(eval, *expr.lhs());
        if (!val.has_value() || !buf.append(*val, expr.rhs())) {
            return std::nullopt;
        }
    }
    return SymbolStore::str_ref(store.string_ref(buf.view()));
}
//! Evaluate the unary operator.
[[nodiscard]] auto evaluate(SymbolStore &store, UnaryOperator op, Symbol rhs) -> std::optional<Symbol>;
//! Evaluate the binary operator.
[[nodiscard]] auto evaluate(SymbolStore &store, Symbol lhs, BinaryOperator op, Symbol rhs) -> std::optional<Symbol>;
//! Evaluate the binary operator informing about huge powers before computing them.
[[nodiscard]] auto evaluate(Logger &log, Location const &loc, SymbolStore &store, Symbol lhs, BinaryOperator op,
                            Symbol rhs) -> std::optional<Symbol>;
//! Check if the binary operator is a power with a huge result.
[[nodiscard]] auto is_huge_pow(Symbol lhs, BinaryOperator op, Symbol rhs) -> bool;
//! Evaluate the term.
//!
//! Note that this will fail if the term contains variables or external
//! functions. Undefined operations are reported as errors.
[[nodiscard]] auto evaluate(Logger &log, SymbolStore &store, ConstMap const &map, Term const &term)
    -> std::optional<Symbol>;

//! Evaluate the given const statements storing the result in the given map.
//!
//! Note that this will fail if the const statements contain variables or external functions. Furthermore, the
//! evaluation fails with an error if the value of a constant is undefined.
void evaluate_const(Logger &log, SymbolStore &store, std::vector<StmConst> const &stms, ConstMap &res);

//! @}

} // namespace CppClingo::Input
