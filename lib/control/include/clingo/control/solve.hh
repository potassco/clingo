#pragma once

#include <clingo/core/backend.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/enum.hh>

#include <potassco/clingo.h>

#include <clasp/literal.h>

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <utility>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

class SolveControl;

//! A bit set of symbol selection flags.
enum class SymbolSelectFlags : uint8_t {
    none = 0,   //!< Select nothing.
    shown = 1,  //!< Select shown atoms and terms.
    atoms = 2,  //!< Select all atoms.
    terms = 4,  //!< Select all terms.
    theory = 8, //!< Select symbols added by theory.
    all = 15,   //!< Select everything.
};
//! Enable bit set operations.
CLINGO_ENABLE_BITSET_ENUM(SymbolSelectFlags);

//! Enumeration of available model flags.
enum class ModelType : uint8_t {
    model = 0,                 //!< The model represents a stable model.
    brave_consequences = 1,    //!< The model represents a set of brave consequences.
    cautious_consequences = 2, //!< The model represents a set of cautious consequences.
};

//! Enumeration of available consequence types.
enum class ConsequenceType : uint8_t {
    false_ = 0,  //!< The literal is not a consequence.
    true_ = 1,   //!< The literal is a consequence.
    unknown = 2, //!< The literal might or might not be a consequence.
};

//! The model class.
class Model {
  public:
    virtual ~Model() = default;

    //! Get the selected symbols in the model.
    //!
    //! @param type which symbols to select
    //! @param res a vector to store the symbols
    void symbols(SymbolSelectFlags type, SymbolVec &res) const { do_symbols(type, res); }
    //! Get the running number of the model.
    //!
    //! @return the number
    [[nodiscard]] auto number() const -> uint64_t { return do_number(); }
    //! Get the type of the model.
    //!
    //! @return the type
    [[nodiscard]] auto type() const -> ModelType { return do_type(); }
    //! Check if the model contains a (symbolic) atom.
    //!
    //! @param sym The symbol representing the atom.
    //! @return whether the atom is contained
    [[nodiscard]] auto contains(Symbol sym) const -> bool { return do_contains(sym); }
    //! Check if a program literal is true in a model.
    //!
    //! @param lit the program literal
    //! @return whether the literal is true
    [[nodiscard]] auto is_true(prg_lit_t lit) const -> bool { return do_is_true(lit); }
    //! Check whether the given literal is a consequence.
    //!
    //! @param lit the literal to check
    //! @return whether the literal is a consequence
    [[nodiscard]] auto is_consequence(prg_lit_t lit) const -> ConsequenceType { return do_is_consequence(lit); }
    //! Get the costs associated with a model.
    //!
    //! @return the costs
    [[nodiscard]] auto costs() const -> std::span<prg_sum_t const> { return do_costs(); }
    //! Get the priorities of the costs.
    //!
    //! @return the priorities
    [[nodiscard]] auto priorities() const -> std::span<prg_weight_t const> { return do_priorities(); }
    //! Check if the model corresponds to an optimal solution.
    //!
    //! @return whether the model is optimal
    [[nodiscard]] auto optimality_proven() const -> bool { return do_optimality_proven(); }
    //! Get the solver/thread id the model was found in.
    //!
    //! @return the thread id
    [[nodiscard]] auto thread_id() const -> prg_id_t { return do_thread_id(); }
    //! Get the context object to control the search.
    //!
    //! @return the context object
    [[nodiscard]] auto context() -> SolveControl & { return do_control(); }

    //! Extend the model with the given symbols.
    void extend(SymbolSpan symbols) { do_extend(symbols); }

  private:
    virtual void do_symbols(SymbolSelectFlags type, SymbolVec &res) const = 0;
    [[nodiscard]] virtual auto do_number() const -> uint64_t = 0;
    [[nodiscard]] virtual auto do_type() const -> ModelType = 0;
    [[nodiscard]] virtual auto do_contains(Symbol sym) const -> bool = 0;
    virtual void do_extend(SymbolSpan symbols) = 0;
    [[nodiscard]] virtual auto do_is_true(prg_lit_t lit) const -> bool = 0;
    [[nodiscard]] virtual auto do_is_consequence(prg_lit_t lit) const -> ConsequenceType = 0;
    [[nodiscard]] virtual auto do_costs() const -> std::span<prg_sum_t const> = 0;
    [[nodiscard]] virtual auto do_priorities() const -> std::span<prg_weight_t const> = 0;
    [[nodiscard]] virtual auto do_optimality_proven() const -> bool = 0;
    [[nodiscard]] virtual auto do_thread_id() const -> prg_id_t = 0;
    [[nodiscard]] virtual auto do_control() -> SolveControl & = 0;
};
//! A unique pointer to a model.
using UModel = std::unique_ptr<Model>;

//! The solve result.
//!
//! This is a bitset. For example, a result can be both satisfiable and
//! interrupted.
enum class SolveResult : uint8_t {
    empty = 0,         //!< No flags set.
    satisfiable = 1,   //!< The search produced at least one model.
    unsatisfiable = 2, //!< The search finished and no model was produced.
    exhausted = 4,     //!< The search has been exhausted.
    interrupted = 8,   //!< The search has been interrupted.
};
//! Enable bit set operations.
CLINGO_ENABLE_BITSET_ENUM(SolveResult);

//! A handle to control a running search.
class SolveHandle {
  public:
    //! Destroy the handle.
    //!
    //! The destructor stops the search but does not finalize it. Errors are
    //! not reported and the program is not simplified. Call get() or cancel()
    //! before to finalize the search.
    virtual ~SolveHandle() = default;

    //! Get the result of a search.
    //!
    //! This call blocks until search has completed. Once the search has
    //! finished, it finalizes the search simplifying the program for the next
    //! step.
    //!
    //! @return the solve result
    auto get() -> SolveResult { return do_get(); }
    //! Cancel the current search.
    //!
    //! This call blocks until search has stopped. Like get(), it finalizes the
    //! search.
    void cancel() { do_cancel(); }
    //! Request the current search to stop without waiting for it.
    //!
    //! Use get() or wait() to wait until search has stopped. Like resume(),
    //! this invalidates the current model.
    void interrupt() { do_interrupt(); }
    //! Resume search after a model has been found to start search for the next
    //! one.
    //!
    //! To ease writing while loops, this function can also be called
    //! initially.
    void resume() { do_resume(); }
    //! Get the current model or a nullptr if there is none.
    //!
    //! The function blocks until a model is ready or the search space has been
    //! exhausted.
    //!
    //! The function returns null if the search space has been exhausted or the
    //! search was not started in yield mode.
    //!
    //! @return the model or null
    auto model() -> Model * { return do_model(); }
    //! Get the last model after the search has finished.
    //!
    //! Returns null if the problem is unsatisfiable.
    //!
    //! @return the model or null
    auto last() -> Model const * { return do_last(); }
    //! Get a subset of the assumptions that made the problem unsatisfiable.
    //!
    //! The subset is called an unsatisfiable core and is not necessarily
    //! subset minimal.
    //!
    //! @return the core
    auto core() -> PrgLitSpan { return do_core(); }
    //! Wait for the given amount of time or until the next result is ready.
    //!
    //! The next result is either a model (if yielding was enabled) or a solve
    //! result.
    //!
    //! The function blocks for at most the given amount of time and returns
    //! whether the next result is ready. If the timeout is zero, it can be
    //! used for polling for a result. If the timeout is negative, it blocks
    //! until the next result is ready.
    auto wait(double timeout) -> bool { return do_wait(timeout); }

  private:
    virtual auto do_get() -> SolveResult = 0;
    virtual void do_cancel() = 0;
    virtual void do_interrupt() = 0;
    virtual void do_resume() = 0;
    virtual auto do_model() -> Model * = 0;
    virtual auto do_last() -> Model const * = 0;
    virtual auto do_core() -> PrgLitSpan = 0;
    virtual auto do_wait(double timeout) -> bool = 0;
};
//! A unique pointer for a solve handle.
using USolveHandle = std::unique_ptr<SolveHandle>;

//! The event handler interface.
class SolveEventHandler {
  public:
    virtual ~SolveEventHandler() = default;

    //! Callback to intercept models.
    //!
    //! The function can return false to stop search.
    //!
    //! @param mdl the model
    //! @return whether to continue or stop search
    auto on_model(Model &mdl) -> bool { return do_on_model(mdl); }
    //! Callback to update statistics.
    //!
    //! Applications can add user defined statistics here. Statistics should be
    //! added under keys \ref clingo_user_stats_step and \ref
    //! clingo_user_stats_accu to appear in the text output.
    //!
    //! @param stats a handle to the statistics
    void on_stats(Potassco::AbstractStatistics &stats) { do_on_stats(stats); }
    //! Callback to intercept lower bounds.
    //!
    //! Whenever a (sub)problem is unsatisfiable during optimization, the
    //! current bound is reported as a lower bound.
    //!
    //! @param bound the lower bound
    void on_unsat(Clasp::SumView bound) { do_on_unsat(bound); }
    //! The unsatisfiable core of the current problem.
    //!
    //! @param core the core
    //! @see SolveHandle::core()
    void on_core(Potassco::LitSpan core) { do_on_core(core); }
    //! Callback to inform that the search has finished.
    //!
    //! Note that this function is not called from the main thread when solving
    //! asynchronously to allow for thread synchronization.
    //!
    //! @param result the solve result
    void on_finish(SolveResult result) { do_on_finish(result); }

  private:
    virtual auto do_on_model([[maybe_unused]] Model &mdl) -> bool { return true; }
    virtual void do_on_stats([[maybe_unused]] Potassco::AbstractStatistics &stats) {}
    virtual void do_on_unsat([[maybe_unused]] Clasp::SumView bound) {}
    virtual void do_on_core([[maybe_unused]] Potassco::LitSpan core) {}
    virtual void do_on_finish([[maybe_unused]] SolveResult result) {}
};
//! A unique pointer for an event handler.
using USolveEventHandler = std::unique_ptr<SolveEventHandler>;

//! Hook to extend all solve calls issued while running Controller::main().
//!
//! Unlike an event handler, which belongs to a single solve call, a hook also
//! applies to solve calls issued by scripts and the incremental mode. Hooks are
//! not used if the program is converted instead of solved.
class SolveHook {
  public:
    virtual ~SolveHook() = default;

    //! Prepare for solving.
    //!
    //! Called at the beginning of each solve call before the current step is
    //! completed. Unlike the other callbacks, this one can modify the control.
    //! It must not solve.
    void prepare() { do_prepare(); }
    //! Callback to intercept models before they are passed to the event handler.
    //!
    //! @param mdl the model
    void on_model(Model &mdl) { do_on_model(mdl); }
    //! Callback to update statistics before they are passed to the event handler.
    //!
    //! @param stats a handle to the statistics
    //! @see SolveEventHandler::on_stats()
    void on_stats(Potassco::AbstractStatistics &stats) { do_on_stats(stats); }
    //! Run a custom search in place of the solve call of the default flow.
    //!
    //! The search can ground and solve multiple times. It starts before the hook
    //! has been prepared, which happens in the solve calls of the search.
    //!
    //! @return whether a search was run
    auto solve() -> bool { return do_solve(); }
    //! Whether both hooks have the same effect.
    [[nodiscard]] auto equal(SolveHook const &other) const -> bool { return do_equal(other); }

  private:
    virtual void do_prepare() = 0;
    virtual void do_on_model(Model &mdl) = 0;
    virtual void do_on_stats(Potassco::AbstractStatistics &stats) = 0;
    virtual auto do_solve() -> bool = 0;
    [[nodiscard]] virtual auto do_equal(SolveHook const &other) const -> bool = 0;
};
//! A shared pointer to a solve hook.
//!
//! Solve handles share the hook because they can outlive Controller::main().
using SSolveHook = std::shared_ptr<SolveHook>;

//! The available solve modes.
//!
//! This is a bitset.
enum class SolveMode : uint8_t {
    none = 0,  //!< Default synchronous callback-based solving.
    async = 1, //!< Solve asynchronously in background threads.
    yield = 2, //!< Yield models while solving via `SolveHandle::model()`.
    lock = 4,  //!< Call event handlers in lock-step (see CallbackLock).
};
//! Enable bit set operations.
CLINGO_ENABLE_BITSET_ENUM(SolveMode);

//! The propagator interface.
class Propagator : public Potassco::AbstractPropagator, public Potassco::AbstractHeuristic {
  public:
    //! Can return false to not also register the propagator as a heuristic.
    [[nodiscard]] virtual auto hasHeuristic() const -> bool = 0;
};
//! A unique pointer to a propagator.
using UPropagator = std::unique_ptr<Propagator>;

//! This lock ensures that callbacks during solving are called in lock-step.
//!
//! This lock is required for scripting languages that do not support
//! multi-threading - like for example, the Lua language.
//!
//! While enabled, the caller of the solve functions holds the lock, except
//! while it waits for the search (see unlock_guard). Because callers may
//! change threads between calls, a mutex alone does not suffice, since only the
//! thread that locked it may unlock it.
//!
//! @note This does not use std::binary_semaphore because its acquire function
//! can block forever in libstdc++ although the semaphore has been released (GCC
//! bug 104928).
class CallbackLock {
  public:
    //! Acquire the lock.
    void lock() {
        if (enabled_) {
            auto guard = std::unique_lock{mutex_};
            released_.wait(guard, [this] { return !locked_; });
            locked_ = true;
        }
    }
    //! Try to acquire the lock without waiting.
    //!
    //! @return whether the lock was acquired
    [[nodiscard]] auto try_lock() -> bool {
        if (!enabled_) {
            return true;
        }
        auto guard = std::scoped_lock{mutex_};
        return !std::exchange(locked_, true);
    }
    //! Release the lock.
    void unlock() {
        if (enabled_) {
            auto guard = std::scoped_lock{mutex_};
            locked_ = false;
            released_.notify_one();
        }
    }
    //! Enable or disable the lock.
    //!
    //! Enabling the lock acquires it for the caller.
    void enable(bool state) {
        if (state && !enabled_) {
            locked_ = true;
        }
        enabled_ = state;
    }

  private:
    std::mutex mutex_;
    std::condition_variable released_;
    bool enabled_ = false;
    bool locked_ = false;
};

//! RAII helper to release a lock temporarily.
template <class M> class unlock_guard {
  public:
    //! Constructor releasing the lock.
    explicit unlock_guard(M &mut) : mut_{&mut} { mut_->unlock(); }
    unlock_guard(unlock_guard const &) = delete;
    unlock_guard(unlock_guard &&) = delete;
    auto operator=(unlock_guard const &) -> unlock_guard & = delete;
    auto operator=(unlock_guard &&) -> unlock_guard & = delete;
    //! Destructor reacquiring the lock.
    ~unlock_guard() { mut_->lock(); }

  private:
    M *mut_;
};

//! @}

} // namespace CppClingo::Control
