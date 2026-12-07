#pragma once

#include <clingo/input/options.hh>

#include <clingo/core/core.hh>

#include <clingo/util/enum.hh>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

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
    //! How to penalize literals that turn assignments into checks.
    AssignmentHeuristic assign = AssignmentHeuristic::static_;
};

//! Stop condition for incremental mode.
enum class IStop : uint8_t {
    none,    //!< Do not consider solve result.
    sat,     //!< Stop when satisfiable.
    unsat,   //!< Stop when unsat.
    unknown, //!< Stop when interrupted.
};

//! Enumeration of available application modes.
enum class AppMode : uint8_t {
    parse,   //!< Stop processing after parsing.
    rewrite, //!< Stop processing after rewriting.
    ground,  //!< Stop processing after grounding.
    solve,   //!< Stop processing after solving.
};

//! Enumeration of available output formats when in solving mode.
enum class BackendType : uint8_t {
    clasp,   //!< Standard solving mode: use the normal backend (Clasp)
    aspif,   //!< Print program in ASP intermediate format
    smodels, //!< Print program in smodels format
    reify,   //!< Print program as reified facts
};

//! Enumeration of available options for the reification backend.
enum class ReifyFlags : uint8_t {
    empty = 0,       //!< All flags are disabled
    reify_scc = 1U,  //!< Compute and print SCCs
    reify_step = 2U, //!< Add step numbers
};
//! Enable bit set operations.
CLINGO_ENABLE_BITSET_ENUM(ReifyFlags);

//! Options for the solver.
struct SolverOptions {
    //! The rewrite options.
    Input::RewriteOptions ropts;
    //! Options to fine tune grounding.
    GroundOptions gopts;
    //! Operation mode of the solver.
    AppMode mode = AppMode::solve;
    //! Output format to use when in solving mode.
    BackendType backend_type = BackendType::clasp;
    //! Reification flags.
    ReifyFlags reify_flags = {}; // NOLINT
    //! The minimum number of incremental steps.
    size_t imin = 0;
    //! The maximum number of incremental steps.
    std::optional<size_t> imax = std::nullopt;
    //! The stop condition for the incremental mode.
    IStop istop = IStop::sat;
    //! The name of the query atom.
    std::string iquery = "query";
    //! Restrict to single shot-solving.
    bool single_shot = false;
};

//! @}

} // namespace CppClingo::Control
