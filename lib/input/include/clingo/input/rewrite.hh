#pragma once

#include <clingo/input/rewrite/rewrite_context.hh>
#include <clingo/input/statement.hh>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

//! Rewrite the given statement adding the results to the statement vector.
//!
//! Theory atoms are parsed, anonymous variables replaced, and pools
//! expanded. Each resulting statement is then projected (depending on the
//! options), its parameters are substituted, and it is normalized
//! (simplification, unpooling relations, substituting assignments, and
//! computing bounds) before its safety is checked.
//!
//! Returns false if errors have been reported. Then the added statements must
//! not be used.
[[nodiscard]] auto rewrite(RewriteContext &ctx, Stm const &stm, StmVec &stms) -> bool;

//! @}

} // namespace CppClingo::Input
