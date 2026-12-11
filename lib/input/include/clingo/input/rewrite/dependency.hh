#pragma once

#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>
#include <clingo/input/term.hh>

#include <clingo/core/location.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/enum.hh>
#include <clingo/util/ordered_map.hh>
#include <clingo/util/unordered_map.hh>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

// examples:
// - h :- a : b, not c; d; not e.
//   - depend:
//     - positive: a, d
//     - negative: b, c, e
//   - provide: h
// - h :- { a; b } >= 1.
//   - depend:
//     - positive: a, b
//   - provide: h
// - h :- { a; b } <= 1.
//   - depend:
//     - negative: a, b
//   - provide: h
// - h :- { a; b } != 1.
//   - depend:
//     - positive: a, b
//     - negative: a, b
//   - provide: h
// - {h} :- a.
//   - depend:
//     - positive: a
//   - provide: h
// - g | h :- a.
//   - depend:
//     - positive: a
//   - provide: g, h
//
// The head atoms of choices and disjunctions are not dependencies; such
// statements are marked as not normal instead. Components are ordered by
// priority so that normal rules defining their head atoms come first where
// the dependencies allow it.

// graph:
// - n: number of statements
// - m: number of atoms in depends
// - nodes: [0,n) + [n,n+m)
// - statement depends on atoms occurring in it (either positively or negatively)
// - component graph uses both dependencies
// - refined component graph only considers positive ones

//! The head atoms of statements by signature.
//!
//! This is used to check whether a body literal might be derived by some
//! statement.
class Providers {
  public:
    //! Collect the head atoms of the given statements.
    Providers(SymbolStore &store, std::vector<Stm> const &stms);

    //! Check whether some head atom unifies with the given term.
    [[nodiscard]] auto provides(Term const &term) const -> bool;

  private:
    SymbolStore *store_;
    Util::unordered_map<Sig, std::vector<Term>> heads_;
};

//! Analyze the given statements organizing them in components for grounding.
auto analyze(SymbolStore &store, std::vector<Stm> const &stms, std::vector<Stm const *> *srcs) -> Components;

//! Analyze the given statement adding provided and dependent predicates.
void analyze(Stm const &stm, SharedSigSet &provide, Util::ordered_map<SharedSig, Location> &depend);

//! Try to unify the two terms.
//!
//! The function also accepts terms with arithmetic terms,
//! which except for special cases are assumed to unify with anything that is not a function or tuple.
//! The store object is required to add auxiliary symbols during unification.
auto unify(SymbolStore &store, Term const &a, Term const &b) -> bool;

//! Output components in the dot language for visualization.
//!
//! This function is intended for debugging.
void visualize(Components const &comps, std::ostream &out);

//! @}

} // namespace CppClingo::Input
