#pragma once

#include <clingo/control/context.hh>

#include <clingo/input/body_literal.hh>
#include <clingo/input/head_literal.hh>

#include <clingo/ground/profile.hh>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

//! Translate head aggregates.
void build_hd_lit(BuildContext &ctx, Input::HdLitAggregate const &lit, Ground::ProfileNodeInternal *node);

//! Translate body aggregates.
void build_bd_lit(BuildContext &ctx, Input::BdLitAggregate const &lit, Ground::ProfileNodeInternal *node);

//! Translate sort aggregates.
void build_bd_lit(BuildContext &ctx, Input::BdLitSort const &lit, Ground::ProfileNodeInternal *node);

//! @}

} // namespace CppClingo::Control
