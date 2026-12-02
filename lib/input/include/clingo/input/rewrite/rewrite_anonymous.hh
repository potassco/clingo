#pragma once

#include <clingo/input/statement.hh>

#include <clingo/core/symbol.hh>

#include <optional>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

//! Give anonymous variables a unique name.
//!
//! The renamed variables stay marked as anonymous.
[[nodiscard]] auto rewrite_anonymous(Stm const &stm, NameGen &gen) -> std::optional<Stm>;

//! @}

} // namespace CppClingo::Input
