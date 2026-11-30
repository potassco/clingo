#pragma once

#include <clingo/core/symbol.hh>

#include <utility>
#include <vector>

namespace CppClingo::Input {

//! @addtogroup input_statement
//! @{

//! Concrete symbols for a program statement.
//!
//! @see StmProgram
using ProgramParam = std::pair<SharedString, std::vector<SharedSymbol>>;
//! A list of program params.
using ProgramParamVec = std::vector<ProgramParam>;

//! @}

} // namespace CppClingo::Input
