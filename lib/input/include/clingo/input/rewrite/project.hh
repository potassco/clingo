#pragma once

#include <clingo/input/body_literal.hh>
#include <clingo/input/head_literal.hh>
#include <clingo/input/literal.hh>
#include <clingo/input/options.hh>
#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>
#include <clingo/input/term.hh>

#include <clingo/core/symbol.hh>

#include <clingo/util/unordered_map.hh>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

//! Helper to gather projection related arguments.
class ProjectionMap {
  public:
    //! Constructor taking the mode which variables to project and a map with counts of variables.
    explicit ProjectionMap(ProjectionMode mode, Util::unordered_map<String, size_t> const &counts)
        : counts_{&counts}, mode_{mode} {};
    //! Return whether a the given variable should be projected.
    //!
    //! Only variables with a count of exactly one can be projected while the mode adds further restrictions.
    [[nodiscard]] auto projectable(String const &var, bool anonymous) const -> bool;
    //! Return the variable counts.
    [[nodiscard]] auto counts() const -> Util::unordered_map<String, size_t> const &;
    //! Return the mode.
    [[nodiscard]] auto mode() const -> ProjectionMode;

  private:
    //! The variable counts.
    Util::unordered_map<String, size_t> const *counts_;
    //! The projection mode.
    ProjectionMode mode_;
};

//! Project variables according to given projection mode.
[[nodiscard]] auto project(Term const &term, ProjectionMap project) -> std::optional<Term>;

//! Project variables according to given projection mode.
[[nodiscard]] auto project(Lit const &lit, ProjectionMap project) -> std::optional<Lit>;

//! Project variables according to given projection mode.
[[nodiscard]] auto project(HdLit const &lit, ProjectionMap project) -> std::optional<HdLit>;

//! Project variables according to given projection mode and scope.
//!
//! Some literal occurrences cannot be projected preserving equivalence.
//! For example, variables in nonmonotone aggregates are only projected in
//! classical scope, that is, in bodies of rules whose heads derive no atoms.
[[nodiscard]] auto project(BdLit const &lit, ProjectionMap project, bool in_classical_scope) -> std::optional<BdLit>;

//! Project variables according to given projection mode.
//!
//! Projection runs after simplification, so it sees the final number of
//! occurrences of variables. Anonymous variables in negative scope are
//! projected separately before simplification because this affects safety
//! (see project_anonymous).
[[nodiscard]] auto project(ProjectionMode mode, Stm const &stm) -> std::optional<Stm>;

//! @}

} // namespace CppClingo::Input
