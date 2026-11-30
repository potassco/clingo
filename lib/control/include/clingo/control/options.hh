#pragma once

#include <clingo/core/core.hh>

#include <clingo/util/enum.hh>

#include <cstdint>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

//! Bitset of enabled builtin includes.
enum class BuiltinIncludes : uint8_t {
    empty = 0,   //!< The empty set.
    incmode = 1, //!< Enable the incremental mode.
};
//! Indicate that the builtin includes type is a bitset.
CLINGO_ENABLE_BITSET_ENUM(BuiltinIncludes);

//! Options to fine-tune the grounding process.
struct GroundOptions {
    //! Function to combine estimates for recursive domains.
    EstimateFunction fun = EstimateFunction::average;
    //! Selector to choose what kind of literals to use for recursive domains.
    EstimateSelector sel = EstimateSelector::pred;
};

//! @}

} // namespace CppClingo::Control
