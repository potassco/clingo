#pragma once

#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>

#include <clingo/input/rewrite/rewrite_context.hh>

#include <clingo/util/result.hh>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

//! Compute bounds from comparisons and intervals.
//!
//! The state is false if the bounds of some literals are unsatisfiable. Then
//! the result can contain empty intervals, which simplification removes.
[[nodiscard]] auto compute_bounds(RewriteContext &ctx, Stm const &stm) -> Util::ResultState<Stm>;

//! @}

} // namespace CppClingo::Input
