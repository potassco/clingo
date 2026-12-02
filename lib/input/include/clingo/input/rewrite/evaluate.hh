#pragma once

#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>
#include <clingo/input/term.hh>

#include <clingo/core/logger.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/unordered_map.hh>

namespace CppClingo::Input {

//! @addtogroup input_evaluate
//! @{

//! Evaluate a format string without fields.
//!
//! Note that this fails if the format string contains fields.
[[nodiscard]] auto evaluate(SymbolStore &store, TermFormatString const &term) -> std::optional<Symbol>;
//! Evaluate the unary operator.
[[nodiscard]] auto evaluate(SymbolStore &store, UnaryOperator op, Symbol rhs) -> std::optional<Symbol>;
//! Evaluate the binary operator.
[[nodiscard]] auto evaluate(SymbolStore &store, Symbol lhs, BinaryOperator op, Symbol rhs) -> std::optional<Symbol>;
//! Evaluate the term.
//!
//! Note that this will fail if the term contains variables or external functions.
[[nodiscard]] auto evaluate(Logger &log, SymbolStore &store, ConstMap const &map, Term const &term)
    -> std::optional<Symbol>;

//! Evaluate the given const statements storing the result in the given map.
//!
//! Note that this will fail if the const statements contain variables or external functions.
void evaluate_const(Logger &log, SymbolStore &store, std::vector<StmConst> const &stms, ConstMap &res);

//! @}

} // namespace CppClingo::Input
