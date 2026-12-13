#pragma once

#include <clingo/control/fwd.hh>
#include <clingo/control/options.hh>

#include <clingo/input/options.hh>
#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>
#include <clingo/input/term.hh>

#include <clingo/ground/fwd.hh>
#include <clingo/ground/profile.hh>
#include <clingo/ground/script.hh>

#include <clingo/core/backend.hh>
#include <clingo/core/core.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/sync.hh>

#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string_view>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

//! A grounder for logic programs.
//!
//! Takes care of parsing, grounding, and output.
class Grounder {
  public:
    Grounder(Grounder const &) = delete;
    Grounder(Grounder &&) = delete;
    auto operator=(Grounder const &) -> Grounder & = delete;
    auto operator=(Grounder &&) -> Grounder & = delete;

    struct Impl;
    //! Create a grounder object.
    Grounder(Logger &log, SymbolStore &store, Input::RewriteOptions const &opts, GroundOptions const &gopts,
             OutputStm &out);
    //! Destroy grounder.
    ~Grounder() noexcept;
    //! Program input.
    //!
    //! The following functions throw if the grounder cannot be used anymore
    //! (see check_usable()). Once the program is unsatisfiable, further input
    //! is ignored without being parsed because the program stays
    //! unsatisfiable.
    //!
    //! @{

    //! Join with the given program.
    void join(Input::UnprocessedProgram const &prg);
    //! Parse a program from the given string.
    auto parse(std::string_view str, Ground::ScriptExec *code = nullptr, ProgramBackend *prg = nullptr,
               TheoryBackend *thy = nullptr) -> BuiltinIncludes;
    //! Parse the given files.
    auto parse(std::span<std::string_view const> const &files, Ground::ScriptExec *code = nullptr,
               ProgramBackend *prg = nullptr, TheoryBackend *thy = nullptr) -> BuiltinIncludes;
    //! Define a constant.
    void add_const(String name, Symbol value);

    //! @}

    //! Get the const map.
    auto const_map() -> Input::ConstMap const &;
    //! Mark the current program as unsatisfiable.
    void mark_unsat();
    //! Begin a new solving step.
    void begin_step();
    //! Throw if the grounder cannot be used anymore.
    //!
    //! This is the case after grounding was interrupted or failed with an
    //! exception because the program is then only partially grounded.
    void check_usable() const;
    //! Ground the program.
    //!
    //! Throws if the grounder cannot be used anymore (see check_usable()).
    [[nodiscard]] auto ground(Input::ProgramParamVec const &params, Ground::ScriptCallback *context = nullptr,
                              Util::StopFlag *stop = nullptr) -> GroundResult;
    //! Print per step summaries.
    void print_summary(bool final);
    //! Accept a visitor for the profile nodes.
    void accept(Ground::ProfileNode::Visitor const &visit) const;

    //! Output the current unprocessed program.
    void output_unprocessed_program(std::ostream &out);
    //! Output the current program.
    void output_program(std::ostream &out);
    //! Show the given signature.
    //!
    //! Throws if the grounder cannot be used anymore (see check_usable()).
    void show(Input::SharedSig const &sig);
    //! Mark the given signature as defined.
    void mark_sig(Input::Sig const &sig);

    //! Get the program parts to ground.
    [[nodiscard]] auto get_parts() -> std::optional<Input::StmParts> const &;
    //! Set the program parts to ground.
    void set_parts(std::optional<Input::StmParts> parts);
    //! Set the program parts to ground.
    //!
    //! The parts are associated with location <cmd>.
    void set_parts(Input::ProgramParamVec parts);
    //! Get the associated base.
    [[nodiscard]] auto base() -> Ground::Bases &;
    //! Get the associated base.
    [[nodiscard]] auto base() const -> Ground::Bases const &;
    //! Get the contained symbol store.
    [[nodiscard]] auto store() const -> SymbolStore &;
    //! Get the contained logger.
    [[nodiscard]] auto log() const -> Logger &;

  private:
    //! Prepare a program for grounding.
    void prepare_();

    std::unique_ptr<Impl> impl_;
};

//! @}

} // namespace CppClingo::Control
