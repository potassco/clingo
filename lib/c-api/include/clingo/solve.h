#ifndef CLINGO_SOLVE_H
#define CLINGO_SOLVE_H

#include <clingo/core.h>
#include <clingo/model.h>
#include <clingo/stats.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct clingo_control clingo_control_t;

//! @example solve.c
//! The example shows how to solve iteratively and in the background.
//!
//! ## Output (approximately) ##
//!
//! ~~~~~~~~~~~~
//! $ ./solve
//! yield model: a
//! yield model: b
//! yield result: SAT
//! async model: a
//! async model: b
//! async result: SAT
//! ~~~~~~~~~~~~
//!
//! ## Code ##

//! @addtogroup c_solve Solving
//! @{

//! @enum clingo_solve_result_e
//! Enumeration of bit masks for solve call results.
//!
//! @note Neither ::clingo_solve_result_satisfiable nor
//! ::clingo_solve_result_exhausted is set if the search is interrupted and no
//! model was found.
//!
//! @see clingo_control_interrupt()
enum clingo_solve_result_e {
    clingo_solve_result_empty = 0,         //!< An uninitialized solve result.
    clingo_solve_result_satisfiable = 1,   //!< The last solve call found a solution.
    clingo_solve_result_unsatisfiable = 2, //!< The last solve call did not find a solution.
    clingo_solve_result_exhausted = 4,     //!< The last solve call completely exhausted the search space.
    clingo_solve_result_interrupted = 8,   //!< The last solve call was interrupted.
};
//! Corresponding type to ::clingo_solve_result_e.
typedef unsigned clingo_solve_result_bitset_t;

//! Enumeration of solve modes.
//!
//! With ::clingo_solve_mode_lock, the event handlers of the search, the model
//! printer of clingo_main(), and the callbacks of propagators run one at a
//! time and only while the caller is inside a function of the control object
//! or the solve handle. This is meant for language bindings that do not
//! support multiple threads. Warnings of the solver are passed to the logger
//! under the same rule; if that is not possible without waiting during a
//! search, they are printed to stderr instead.
enum clingo_solve_mode_e {
    clingo_solve_mode_default = 0, //!< The default solve mode.
    clingo_solve_mode_async = 1,   //!< Enable non-blocking search.
    clingo_solve_mode_yield = 2,   //!< Yield models in calls to clingo_solve_handle_model.
    clingo_solve_mode_lock = 4,    //!< Ensure callbacks are executed in lock-step.
};
//! Corresponding type to ::clingo_solve_mode_e.
typedef unsigned clingo_solve_mode_bitset_t;

//! The solve event handler interface.
//!
//! All callbacks may be NULL.
typedef struct clingo_solve_event_handler {
    //! Call back to intercept models.
    //!
    //! @param model the model
    //! @param data the user data
    //! @param goon whether to stop or continue
    //! @return whether the call was successful
    bool (*model)(clingo_model_t *model, void *data, bool *goon);
    //! Callback to intercept lower bounds.
    //!
    //! @param values the values of the current lower bound
    //! @param size the number of values in the lower bound
    //! @param data the user data
    //! @return whether the call was successful
    bool (*unsat)(int64_t const *values, size_t size, void *data);
    //! Callback to extend statistics.
    //!
    //! @param stats the stats object
    //! @param data the user data
    //! @return whether the call was successful
    bool (*stats)(clingo_stats_t *stats, void *data);
    //! Callback to notify that the search has finished.
    //!
    //! This can be used for thread synchronization as the function is not
    //! called in the main thread when solving asynchronously. If a signal or
    //! time limit stopped the search, the result is interrupted.
    //!
    //! @param result the solve result
    //! @param data the user data
    void (*finish)(clingo_solve_result_bitset_t result, void *data);
    //! Callback to free the userdata of the handler.
    //!
    //! @param data the user data
    void (*free)(void *data);
} clingo_solve_event_handler_t;

//! Search handle to a solve call.
//!
//! @see clingo_control_solve()
typedef struct clingo_solve_handle clingo_solve_handle_t;

//! Get the next solve result.
//!
//! Blocks until the result is ready.
//! When yielding partial solve results can be obtained, i.e.,
//! when a model is ready, the result will be satisfiable but neither the search exhausted nor the optimality proven.
//! Once the search has finished, the function finalizes it.
//!
//! The function fails if a signal or time limit of an application stopped the
//! search. Solving again fails, too, because further signals are ignored.
//!
//! @param[in] handle the target
//! @param[out] result the solve result
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_get(clingo_solve_handle_t *handle,
                                                       clingo_solve_result_bitset_t *result);
//! Wait for the specified amount of time to check if the next result is ready.
//!
//! If the time is set to zero, this function can be used to poll if the search is still active.
//! If the time is negative, the function blocks until the search is finished.
//! If the search is not asynchronous, it advances only in the calling thread
//! and the function blocks until the next result is ready, whatever the time.
//!
//! @param[in] handle the target
//! @param[in] timeout the maximum time to wait
//! @param[out] result whether the search has finished
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_wait(clingo_solve_handle_t *handle, double timeout, bool *result);
//! Get the next model (or zero if there are no more models).
//!
//! @param[in] handle the target
//! @param[out] model the model (it is NULL if there are no more models)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_model(clingo_solve_handle_t *handle, clingo_model_t **model);
//! When a problem is unsatisfiable, get a subset of the assumptions that made the problem unsatisfiable.
//!
//! Externals assigned true or false count as assumptions and can be part of
//! the core, too. They appear as literals of their assigned value. The core
//! is not necessarily minimal.
//!
//! If the program is not unsatisfiable, an empty core is returned.
//!
//! @param[in] handle the target
//! @param[out] literals array of literals in the core (optional)
//! @param[out] size the size of the core (optional)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_core(clingo_solve_handle_t *handle,
                                                        clingo_literal_t const **literals, size_t *size);
//! When a problem is satisfiable and the search is finished, get the last
//! computed model.
//!
//! If the program is unsatisfiable or the search is not finished, model is set to NULL.
//!
//! @param[in] handle the target
//! @param[out] model the last computed model (or NULL if the program is unsatisfiable or the search is still ongoing)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_last(clingo_solve_handle_t *handle, clingo_model_t const **model);
//! Discards the last model and starts the search for the next one.
//!
//! If the search has been started asynchronously, this function continues the
//! search in the background.
//!
//! @note This function does not block.
//!
//! @param[in] handle the target
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_resume(clingo_solve_handle_t *handle);
//! Stop the running search and block until done.
//!
//! Like clingo_solve_handle_get(), this finalizes the search.
//!
//! @param[in] handle the target
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_cancel(clingo_solve_handle_t *handle);
//! Request the running search to stop without waiting for it.
//!
//! Use clingo_solve_handle_wait() or clingo_solve_handle_get() to wait until
//! the search has stopped. The solve result then indicates that the search was
//! interrupted unless it finished before. Like clingo_solve_handle_resume(),
//! this invalidates the current model.
//!
//! @note This function does not block. It is the only function of a solve
//! handle that may be called from another thread while a function of the
//! handle runs.
//!
//! @param[in] handle the target
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_solve_handle_interrupt(clingo_solve_handle_t *handle);
//! Stop the running search and free the handle.
//!
//! Blocks until the search is stopped. Unlike clingo_solve_handle_get() and
//! clingo_solve_handle_cancel(), the function does not finalize the search:
//! errors are not reported and the program is not simplified for the next
//! step. Call one of them before to finalize the search.
//!
//! @param[in] handle the target (may be NULL)
CLINGO_VISIBILITY_DEFAULT void clingo_solve_handle_free(clingo_solve_handle_t *handle);

//! Solve the currently grounded logic program enumerating its models.
//!
//! See the @ref c_solve module for more information.
//!
//! The handler takes ownership of the user data, which is freed via its free
//! callback also if the function fails.
//!
//! @param[in] control the target
//! @param[in] mode configures the search mode (a bitset of ::clingo_solve_mode_e)
//! @param[in] assumptions array of assumptions to solve under
//! @param[in] assumptions_size number of assumptions
//! @param[in] handler the event handler to register (may be NULL)
//! @param[in] data the user data for the event handler
//! @param[out] handle handle to the current search to enumerate models
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_logic if an earlier grounding was interrupted or failed or
//!   a search is still active, that is, it has not yet reported that it
//!   finished
//! - ::clingo_result_runtime if a signal or time limit of an application
//!   stopped an earlier search
CLINGO_VISIBILITY_DEFAULT bool clingo_control_solve(clingo_control_t *control, clingo_solve_mode_bitset_t mode,
                                                    clingo_literal_t const *assumptions, size_t assumptions_size,
                                                    clingo_solve_event_handler_t const *handler, void *data,
                                                    clingo_solve_handle_t **handle);

//! @}

#ifdef __cplusplus
}
#endif

#endif
