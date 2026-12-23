#pragma once

#include <clingo/control/config.hh>
#include <clingo/control/fwd.hh>
#include <clingo/control/options.hh>
#include <clingo/control/script.hh>
#include <clingo/control/solve.hh>

#include <clingo/input/options.hh>

#include <clingo/ground/profile.hh>
#include <clingo/ground/script.hh>

#include <clingo/output/fwd.hh>

#include <clingo/core/backend.hh>
#include <clingo/core/core.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/print.hh>
#include <clingo/util/sync.hh>

#include <potassco/basic_types.h>

#include <clasp/util/misc_types.h>

#include <cstdio>
#include <functional>
#include <memory>
#include <span>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

//! Object to provide access to the backend.
//!
//! This backend is intended to be used in the C API to extend the ground
//! program representation.
//!
//! Logically, adding a block of rules via the backend can be seen like a call
//! to ground. In fact, ground is called with an empty part list when the
//! handle is closed to run the required finalization logic (grounding
//! currently does not involve dedicated initialization).
//!
//! Note that symbols added via the backend are not added to the domains of
//! the grounder. This has to be done using add_atom().
//!
//! Once the program is unsatisfiable, it cannot be extended anymore and
//! changes are discarded.
class BackendHandle {
  public:
    //! Get the backend to add statements to the ground program.
    //!
    //! This is the backend the grounder writes to. Statements are passed to
    //! the solver or, if the program is converted, to the output.
    //!
    //! @return the backend or nullptr if changes are discarded
    [[nodiscard]] auto backend() -> ProgramBackend * { return do_backend(); }
    //! Get the theory.
    //!
    //! @return the theory
    [[nodiscard]] auto theory() -> Output::TheoryData & { return do_theory(); }
    //! The symbol store.
    //!
    //! @return the symbol store
    [[nodiscard]] auto store() -> SymbolStore & { return do_store(); }
    //! Add a literal for the given symbol.
    //!
    //! Returns the literal of an existing symbolic atom or introduces a new one.
    //!
    //! If changes are discarded, an unused literal is returned.
    //!
    //! @param atom the symbol
    //! @return the literal of the symbolic atom
    [[nodiscard]] auto add_atom(Symbol atom) -> prg_lit_t { return do_add_atom(atom); }
    //! Add a fresh atom without symbol.
    //!
    //! @return the literal of the atom
    [[nodiscard]] auto new_atom() -> prg_lit_t { return do_new_atom(); }
    //! Add a rule.
    //!
    //! Unlike rules added via backend(), facts are also passed on to the
    //! grounder when the handle is closed, which matters if the program is
    //! converted instead of solved.
    //!
    //! @param head the head atoms
    //! @param body the body literals
    //! @param choice whether the head is a choice
    void rule(PrgLitSpan head, PrgLitSpan body, bool choice) { do_rule(head, body, choice); }
    //! Close the handle.
    //!
    //! This function must be called before continuing to use the associated
    //! controller. Closing an already closed handle has no effect. All other
    //! functions throw a logic error once the handle is closed.
    void close() { do_close(); }
    //! Destroy the handle.
    //!
    //! The destructor does not close the handle. If the handle is destroyed
    //! without closing it, the added rules remain in the program but
    //! grounding is not finalized. The grounder does not know about added
    //! facts and added atoms do not appear in models.
    virtual ~BackendHandle() = default;

  private:
    virtual auto do_backend() -> ProgramBackend * = 0;
    virtual auto do_theory() -> Output::TheoryData & = 0;
    virtual auto do_store() -> SymbolStore & = 0;
    virtual auto do_add_atom(Symbol atom) -> prg_lit_t = 0;
    virtual auto do_new_atom() -> prg_lit_t = 0;
    virtual void do_rule(PrgLitSpan head, PrgLitSpan body, bool choice) = 0;
    virtual void do_close() = 0;
};
//! A unique pointer to a backend handle.
using UBackendHandle = std::unique_ptr<BackendHandle>;

//! Event emitted by the controller after the program is grounded.
// TODO: Simplify/Move on next output refactoring
class Grounded : public Clasp::Event {
  public:
    //! Construct a grounded event.
    explicit Grounded(Input::ProgramParamVec const &params)
        : Event(this, subsystem_load, verbosity_quiet, exit), params(params) {}
    //! The program parts that have been grounded.
    std::span<Input::ProgramParamVec::value_type const> params;
};

//! This callback interface provides grounding events.
//!
//! It extends the script callback interface with a callback that is called
//! when grounding has finished.
class GroundEventHandler : public Ground::ScriptCallback {
  public:
    //! Callback to inform that the grounding has finished.
    //!
    //! Note that this function is not called from the main thread when grounding
    //! asynchronously to allow for thread synchronization.
    //!
    //! @param result the result of the ground call
    void finish(GroundResult result) noexcept { do_finish(result); }

  private:
    virtual void do_finish([[maybe_unused]] GroundResult result) noexcept {}
};

//! A unique pointer to a ground event handler.
using UGroundEventHandler = std::unique_ptr<GroundEventHandler>;

//! A handle for asynchronous grounding.
//!
//! The handle can be moved but not copied.
class GroundHandle {
  public:
    //! Start grounding with the given params and context.
    GroundHandle(Controller &controller, Input::ProgramParamVec params, UGroundEventHandler handler);
    //! Destroy the ground handle.
    //!
    //! If grounding has not stopped yet, this requests grounding to stop and
    //! joins the grounding thread.
    ~GroundHandle() noexcept;

    //! Prevent copying.
    GroundHandle(GroundHandle const &other) = delete;
    //! Enable moving.
    GroundHandle(GroundHandle &&other) noexcept;
    //! Enable moving.
    auto operator=(GroundHandle &&other) noexcept -> GroundHandle &;
    //! Prevent copying.
    auto operator=(GroundHandle const &other) -> GroundHandle & = delete;

    //! Wait for grounding to finish.
    //!
    //! If the timeout is greater than zero, the method blocks for at most
    //! timeout seconds. If the timeout is zero, the method does not block. If
    //! the timeout is negative, the method blocks until grounding has
    //! finished.
    //!
    //! The function returns true if grounding has finished, false otherwise.
    //!
    //! @param timeout The maximum time to wait in seconds.
    [[nodiscard]] auto wait(double timeout) -> bool;
    //! Get the result of grounding.
    //!
    //! Blocks until grounding has finished. Raises exceptions thrown during
    //! grounding.
    [[nodiscard]] auto get() -> GroundResult;
    //! Stop grounding.
    //!
    //! Blocks until grounding has finished.
    void cancel();
    //! Request grounding to stop without waiting for it.
    //!
    //! Use wait() or get() to wait until grounding has stopped.
    void interrupt() noexcept;

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

//! Controls grounding and solving of logic programs.
//!
//! Takes care of parsing, grounding, and solving.
class Controller {
  public:
    Controller(Controller const &) = delete;
    Controller(Controller &&) = delete;
    auto operator=(Controller const &) -> Controller & = delete;
    auto operator=(Controller &&) -> Controller & = delete;

    //! Create a controller.
    //!
    //! In solving mode, this starts the given clasp object. If clasp has no
    //! event handler yet, the controller forwards clasp's warnings to the logger.
    //!
    //! @param incremental whether to start clasp with program updates enabled
    Controller(Clasp::ClaspFacade &clasp, Clasp::Cli::ClaspCliConfig &config, Logger &log, SymbolStore &store,
               Scripts &scripts, ControllerOptions opts, bool incremental, FILE *out = stdout);
    //! Destroy the controller.
    ~Controller();

    //! Parse, ground, and solve a program.
    void main(std::span<std::string_view const> const &files);
    //! Ground and solve a program.
    //!
    //! The hook applies to all solve calls issued until the function returns,
    //! including the ones of nested calls without a hook. Passing a different
    //! hook in a nested call is an error.
    //!
    //! The function returns normally if a signal or time limit stops the
    //! search, except if this happens in the main function of a script. Solving
    //! again fails.
    //!
    //! @param hook optional hook to extend solve calls
    void main(SSolveHook hook = nullptr);

    //! Prepare the controller for multi-shot solving.
    //!
    //! In single-shot mode, the program is only kept and not made updatable.
    //! This keeps the mapping from program atoms to solver literals for
    //! inspecting models and the program after the search.
    void enable_updates();

    //! Keep the program after the search without making it updatable.
    //!
    //! This keeps the mapping from program atoms to solver literals for
    //! inspecting models, which clasp otherwise releases when preparing the
    //! search.
    void keep_program();

    //! Enable the given includes.
    //!
    //! Unprocessed programs do not store info about inbuilt includes. This
    //! function allows for enabling them manually.
    void join_includes(BuiltinIncludes includes);
    //! Parse a program from the given string.
    void parse(std::string_view str);
    //! Parse the given files.
    void parse(std::span<std::string_view const> const &files);
    //! Parse with optional backends.
    void parse_with(std::function<BuiltinIncludes(ProgramBackend *, TheoryBackend *)> const &cb);

    //! Define a constant.
    void add_const(String name, Symbol value);
    //! Ground the program asynchronously.
    //!
    //! Like a solve handle, the returned handle has to be destroyed before
    //! the program can be modified or solved again.
    [[nodiscard]] auto start_ground(Input::ProgramParamVec params, UGroundEventHandler handler) -> GroundHandle;
    //! Ground the program.
    auto ground(Input::ProgramParamVec const &params, Ground::ScriptCallback *ctx, Util::StopFlag *stop = nullptr)
        -> GroundResult;
    //! Solve the program.
    //!
    //! A control has at most one solve, ground, or backend handle. While it
    //! exists, the program cannot be parsed, grounded, extended via the
    //! backend, or solved again. In single-shot mode, this holds for good once
    //! solving started.
    //!
    //! @param handler optional event handler
    //! @param assumptions assumptions for solving
    //! @param mode mode for solving
    //! @return solve handle to control the search
    auto solve(USolveEventHandler handler = {}, PrgLitSpan assumptions = {}, SolveMode mode = SolveMode::none)
        -> USolveHandle;

    //! Output the current unprocessed program.
    void output_unprocessed_program(std::ostream &out);

    //! Output the current program.
    void output_program(std::ostream &out);

    //! Map the given clasp model to the clingo one.
    auto map_model(Clasp::Model const &mdl) -> Model &;

    //! Get the output buffer.
    //!
    //! If the control object has been constructed without an output FILE, this
    //! buffer contains the output of the textoutput.
    [[nodiscard]] auto buf() -> Util::OutputBuffer &;

    //! Get the output stream.
    //!
    //! This stream simply forwards to the underlying output buffer.
    [[nodiscard]] auto stream() -> Util::OutputStream &;

    //! Get a handle that provides access to the backend to add atoms and rules.
    //!
    //! Like a solve handle, the returned handle has to be closed or destroyed
    //! before the program can be modified or solved again.
    [[nodiscard]] auto backend() -> UBackendHandle;

    //! Get the underlying clasp facade.
    [[nodiscard]] auto clasp_facade() -> Clasp::ClaspFacade &;

    //! Get the underlying clasp facade.
    [[nodiscard]] auto clasp_facade() const -> Clasp::ClaspFacade const &;

    //! Get the configuration of clingo and clasp.
    [[nodiscard]] auto config() -> ClingoConfig &;

    //! Get the statistics.
    [[nodiscard]] auto clasp_stats() -> Potassco::AbstractStatistics const &;

    //! Register the given propagator with the control object.
    //!
    //! @param propagator the propagator
    void register_propagator(UPropagator propagator);

    //! Discard the minimize and/or projection statements of the program.
    //!
    //! @param minimize whether to discard minimize statements
    //! @param project whether to discard projection statements
    void discard(bool minimize, bool project);

    //! Get the controller's callback lock.
    auto get_lock() -> CallbackLock &;

    //! Block execution of the main function in scripts.
    void block_main(bool block);

    //! Get the application mode.
    [[nodiscard]] auto get_mode() const -> AppMode;

    //! Throw a logic error if the program cannot be modified.
    //!
    //! This is the case while a solve, ground, or backend handle exists and,
    //! in single-shot mode, after solving. Functions of the controller that modify
    //! the program check this themselves; this function is for modifications
    //! via grounder().
    void check_idle() const;

    //! Throw a logic error if a solve, ground, or backend handle exists.
    //!
    //! Unlike check_idle(), this allows for inspection after a single-shot
    //! solve.
    void check_no_handle() const;

    //! Get user data for C integration.
    auto user_data() -> void *&;

    //! Interrupt the running (or next search).
    void interrupt() noexcept;

    //! Print per step summaries.
    //!
    //! Currently, outputs profiling data if enabled.
    void print_summary(bool final);

    //! Accept a visitor for the profile nodes.
    void accept(Ground::ProfileNode::Visitor const &visit) const;

    //! Get a view of the atom, term, and theory bases.
    [[nodiscard]] auto base() -> BaseView &;
    //! Get a view of the atom, term, and theory bases.
    [[nodiscard]] auto base() const -> BaseView const &;

    //! Get the grounder.
    //!
    //! The grounder provides access to the non-ground program, for example, to
    //! join programs, define constants, or select the parts to ground.
    [[nodiscard]] auto grounder() -> Grounder &;
    //! Get the grounder.
    [[nodiscard]] auto grounder() const -> Grounder const &;

  private:
    friend class GroundHandle;
    struct Impl;

    //! Ground the program without checking for open handles.
    auto ground_(Input::ProgramParamVec const &params, Ground::ScriptCallback *ctx, Util::StopFlag *stop)
        -> GroundResult;

    std::unique_ptr<Impl> impl_;
};

//! @}

} // namespace CppClingo::Control
