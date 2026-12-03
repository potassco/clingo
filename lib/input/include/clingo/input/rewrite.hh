#pragma once

#include <clingo/input/rewrite/rewrite_context.hh>
#include <clingo/input/statement.hh>

namespace CppClingo::Input {

class TheoryAtomParser;

//! @addtogroup input_rewrite
//! @{

//! Rewrite the given statement.
//!
//! This functions pulls together all the different rewriting steps.
//! There are some optional rewriting steps that can be configured via options.
//!
//! Returns false if errors have been reported. Then the added statements must
//! not be used.
[[nodiscard]] auto rewrite(RewriteContext &ctx, Stm const &stm, StmVec &stms) -> bool;

//! @}

} // namespace CppClingo::Input
