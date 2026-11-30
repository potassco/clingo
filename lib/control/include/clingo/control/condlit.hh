#pragma once

#include <clingo/control/context.hh>

#include <clingo/input/body_literal.hh>
#include <clingo/input/head_literal.hh>
#include <clingo/input/literal.hh>

#include <clingo/ground/profile.hh>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

//! Translate disjunctions.
void build_hd_lit(BuildContext &ctx, Input::HdLitDisjunction const &lit, Ground::ProfileNodeInternal *node);

//! Translate conditional literals.
void build_bd_lit(BuildContext &ctx, Input::BdLitConjunction const &lit, Ground::ProfileNodeInternal *node);

//! @}

} // namespace CppClingo::Control
