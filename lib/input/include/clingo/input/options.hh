#pragma once

#include <clingo/core/symbol.hh>

#include <clingo/util/enum.hh>

#include <cstdint>
#include <utility>
#include <vector>

namespace CppClingo::Input {

//! @addtogroup input_program
//! @{

//! Enumeration to select variables to project.
//!
//! @see Projection
enum class ProjectionMode : uint8_t {
    disabled = 0,  //!< Disable projection.
    anonymous = 1, //!< Only project anonymous variables.
    pure = 2,      //!< Project pure variables.
};

//! Flags to control how profiling information is output.
enum class ProfileFlags : uint8_t {
    off = 0,      //!< Disable profiling.
    detailed = 1, //!< Output detailed profiling information.
    step = 2,     //!< Output profiling information for each step.
    accu = 4,     //!< Output accumulated profiling information.
};
//! Enable bitset operations for ProfileFlags.
CLINGO_ENABLE_BITSET_ENUM(ProfileFlags);

//! Options to configure rewriting.
struct RewriteOptions {
    //! The projection mode.
    ProjectionMode project_mode = ProjectionMode::pure;
    //! Whether to project anonymous variables in negative literals.
    bool project_anonymous = false;
    //! Which profiling information of the grounding process to output.
    ProfileFlags profile = ProfileFlags::off;
};

//! Concrete symbols for a program statement.
//!
//! @see StmProgram
using ProgramParam = std::pair<SharedString, std::vector<SharedSymbol>>;
//! A list of program params.
using ProgramParamVec = std::vector<ProgramParam>;

//! @}

} // namespace CppClingo::Input
