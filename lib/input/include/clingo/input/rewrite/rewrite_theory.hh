#pragma once

#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>

#include <clingo/input/rewrite/rewrite_context.hh>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

//! Parse theory atoms in the given statement with the given parser.
//!
//! This is applied to the written statement before any other rewriting so
//! that errors are reported once per statement and directives are checked
//! against the written body. On errors, the context's error flag is set and
//! std::nullopt is returned.
auto rewrite_theory(RewriteContext &ctx, Stm const &stm) -> std::optional<Stm>;

//! @}

} // namespace CppClingo::Input
