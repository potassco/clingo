#ifndef CLINGO_CONTROL_H
#define CLINGO_CONTROL_H

#include <clingo/core.h>
#include <clingo/ground.h>
#include <clingo/symbol.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct clingo_program clingo_program_t;

//! @example control.c
//! The example shows how to ground and solve a simple logic program, and print
//! its answer sets.
//!
//! ## Output ##
//!
//! ~~~~~~~~~~~~
//! ./control 0
//! Model: a
//! Model: b
//! ~~~~~~~~~~~~
//!
//! ## Code ##

//! @addtogroup c_control
//! @{

//! Control object holding grounding and solving state.
typedef struct clingo_control clingo_control_t;

//! The available application modes.
enum clingo_mode_e {
    clingo_mode_parse = 0,   //!< parse only
    clingo_mode_rewrite = 1, //!< parse and rewrite
    clingo_mode_ground = 2,  //!< parse, rewrite, ground
    clingo_mode_solve = 3,   //!< parse, rewrite, ground, and solve
};
//! The corresponding type to ::clingo_mode_e.
typedef int clingo_mode_t;

//! A map from constants to their values.
typedef struct clingo_const_map clingo_const_map_t;

//! Get the constant with the given name.
//!
//! @param[in] map the target
//! @param[in] name the name of the constant
//! @param[in] name_size the size of the name
//! @param[out] symbol the value of the constant if it was found (optional)
//! @param[out] found whether the constant was found (optional)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_const_map_find(clingo_const_map_t const *map, char const *name, size_t name_size,
                                                     clingo_symbol_t *symbol, bool *found);

//! Get the name and value of the constant at the given index.
//!
//! @param[in] map the target
//! @param[in] index the index of the element (less than the size of the map)
//! @param[out] name the name of the constant (optional)
//! @param[out] symbol the value of the constant (optional)
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_invalid
//! - ::clingo_result_range if the index is out of range
CLINGO_VISIBILITY_DEFAULT bool clingo_const_map_at(clingo_const_map_t const *map, size_t index, clingo_string_t *name,
                                                   clingo_symbol_t *symbol);

//! Get the size of the constant map.
//!
//! @param[in] map the target
//! @param[out] size the size of the map
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_const_map_size(clingo_const_map_t const *map, size_t *size);

//! Create a new control object.
//!
//! A control object has to be released using clingo_control_release().
//!
//! @note Only gringo options (without <code>\-\-output</code>) and clasp's
//! options are supported as arguments, except basic options such as
//! <code>\-\-help</code>.
//!
//! A control object has at most one open solve, ground, or backend handle.
//! While one is open, parsing, grounding, solving, and other changes of the
//! program fail with ::clingo_result_logic. With
//! <code>\-\-single-shot</code>, this holds for good after the first solve
//! call; afterward, the program can only be inspected.
//!
//! The control object acquires a reference to the logger.
//!
//! @param[in] lib clingo library object
//! @param[in] arguments string array of command line arguments
//! @param[in] size size of the arguments array
//! @param[in] logger the logger (NULL to create a default logger)
//! @param[out] control resulting control object
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_new(clingo_lib_t *lib, clingo_string_t const *arguments, size_t size,
                                                  clingo_logger_t *logger, clingo_control_t **control);

//! Increment the reference count of the given control object.
//!
//! @param[in] control the target (may be NULL)
CLINGO_VISIBILITY_DEFAULT void clingo_control_acquire(clingo_control_t *control);

//! Decrement the reference count of the given control object and destroy if zero.
//!
//! @param[in] control the target (may be NULL)
CLINGO_VISIBILITY_DEFAULT void clingo_control_release(clingo_control_t *control);

//! Get the logger of the given control object.
//!
//! The logger is borrowed from the control object; it can be shared with
//! other objects using clingo_logger_acquire().
//!
//! @param[in] control the target
//! @return the logger
CLINGO_VISIBILITY_DEFAULT clingo_logger_t *clingo_control_logger(clingo_control_t *control);

//! Add a function to be called when the given control object is destroyed.
//!
//! Finalizers are called in reverse order of registration after all objects
//! registered with the control object (e.g., propagators) have been released
//! and before the library associated with the control object is released.
//! Language bindings can use this to tie the lifetime of objects to the
//! lifetime of the control object.
//!
//! @param[in] control the target
//! @param[in] finalizer the function to call
//! @param[in] data the user data passed to the finalizer
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_invalid
//! - ::clingo_result_bad_alloc
CLINGO_VISIBILITY_DEFAULT bool clingo_control_add_finalizer(clingo_control_t *control, clingo_finalizer_t finalizer,
                                                            void *data);

//! Set or remove the owner of a control object registered under the given tag.
//!
//! Language bindings can use this to map control objects back to the objects
//! wrapping them. The owner is a borrowed pointer, which must be removed
//! (by passing NULL) before it becomes invalid. Each binding should use its
//! own tag, e.g., the address of a static variable.
//!
//! @param[in] control the target
//! @param[in] tag the tag identifying the binding
//! @param[in] owner the owner or NULL to remove it
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_invalid
//! - ::clingo_result_bad_alloc
CLINGO_VISIBILITY_DEFAULT bool clingo_control_set_owner(clingo_control_t *control, void const *tag, void *owner);

//! Get the owner of a control object registered under the given tag.
//!
//! @param[in] control the target
//! @param[in] tag the tag identifying the binding
//! @return the owner or NULL if there is none
CLINGO_VISIBILITY_DEFAULT void *clingo_control_get_owner(clingo_control_t const *control, void const *tag);

//! Get the configured mode.
//!
//! @param[in] control the target
//! @param[out] mode the mode
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_mode(clingo_control_t *control, clingo_mode_t *mode);

//! Extend the logic program with a program in a file.
//!
//! @param[in] control the target
//! @param[in] files the files to parse
//! @param[in] size the number of files to parse
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_logic if an earlier grounding was interrupted or failed
CLINGO_VISIBILITY_DEFAULT bool clingo_control_parse_files(clingo_control_t *control, clingo_string_t const *files,
                                                          size_t size);

//! Extend the logic program with the given non-ground logic program in string form.
//!
//! After extending the logic program, the corresponding program parts are typically grounded with
//! ::clingo_control_ground.
//!
//! @param[in] control the target
//! @param[in] program string representation of the program
//! @param[in] size the size of the program
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_logic if an earlier grounding was interrupted or failed
CLINGO_VISIBILITY_DEFAULT bool clingo_control_parse_string(clingo_control_t *control, char const *program, size_t size);

//! Ground the selected parts of the current (non-ground) logic program.
//!
//! After grounding, logic programs can be solved with ::clingo_control_solve().
//!
//! @note Parts of a logic program without an explicit <tt>\#program</tt>
//! specification are by default put into a program called `base` without
//! arguments.
//!
//! @see clingo_control_start_ground()
//!
//! The handler takes ownership of the user data, which is freed via its free
//! callback also if the function fails.
//!
//! @param[in] control the target
//! @param[in] parts array of parts to ground
//! @param[in] size size of the parts array
//! @param[in] handler handler for grounding events (may be NULL)
//! @param[in] data user data for the handler
//! @param[out] result the result of grounding
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_logic if an earlier grounding was interrupted or failed
CLINGO_VISIBILITY_DEFAULT bool clingo_control_ground(clingo_control_t *control, clingo_part_t const *parts, size_t size,
                                                     clingo_ground_event_handler_t const *handler, void *data,
                                                     clingo_ground_result_t *result);

//! Start grounding a program asynchronously.
//!
//! The function returns a handle and immediately starts grounding in the
//! background. The handle can be used to wait for the grounding to finish, get
//! the result, or cancel the grounding. Stopping grounding leaves the program
//! partially grounded. There is no way to rollback a partially grounded
//! program, so afterward the control object can no longer be grounded or
//! solved.
//!
//! The returned handle must be freed using ::clingo_ground_handle_free().
//!
//! @see clingo_control_ground()
//!
//! The handler takes ownership of the user data, which is freed via its free
//! callback also if the function fails.
//!
//! @param[in] control the target
//! @param[in] parts array of parts to ground
//! @param[in] size size of the parts array
//! @param[in] handler handler for grounding events (may be NULL)
//! @param[in] data user data for the handler
//! @param[out] handle the resulting ground handle
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_start_ground(clingo_control_t *control, clingo_part_t const *parts,
                                                           size_t size, clingo_ground_event_handler_t const *handler,
                                                           void *data, clingo_ground_handle_t **handle);

struct clingo_theory;

//! Execute the default ground and solve flow after parsing.
//!
//! If a theory is given, it is used for all solve calls issued until the
//! function returns, including the ones issued by the main function of a script
//! or the incremental mode:
//! - The theory is prepared at the beginning of each solve call.
//! - Models and statistics are passed to the theory before they are passed to
//!   the event handler of the solve call. They must not be passed to the theory
//!   again.
//! - If the theory implements a custom search, it replaces the solve call of
//!   the default flow. It is not used by scripts and the incremental mode.
//!
//! The theory is not used if the program is converted instead of solved.
//!
//! The theory has to be registered before calling this function. It must not
//! be destroyed before the control object and solve handles created while the
//! function is running. Nested calls without a theory keep using the current
//! one, and nested calls with a different theory fail.
//!
//! The function succeeds if a signal or time limit of an application stops the
//! search in the default flow, the incremental mode, or the custom search of a
//! theory. The application should then finish because solving again fails. In
//! the main function of a script, the solve call fails instead (see
//! clingo_solve_handle_get()).
//!
//! @param[in] control the target
//! @param[in] theory the ::clingo_theory_t object to use (may be NULL)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_main(clingo_control_t *control, struct clingo_theory const *theory);

//! Get the map of constants.
//!
//! @param[in] control the target
//! @param[out] map the map of constants
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_const_map(clingo_control_t *control, clingo_const_map_t const **map);

//! Get the output of the text output.
//!
//! The buffer is only available for standalone control objects. Buffers of
//! control objects associated with application objects are regularly flushed
//! to stdout.
//!
//! The string is valid until the buffer is modified.
//!
//! @param[in] control the target
//! @param[out] result the resulting string
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_buffer(clingo_control_t *control, clingo_string_t *result);

//! Replace the content of the text output buffer.
//!
//! For example, passing an empty string clears the buffer, which is useful to
//! avoid accumulating output over multiple steps. Note that when appending
//! with an automatic preamble, clingo_control_write_aspif() writes the aspif
//! preamble only if the buffer is empty. For control objects associated with
//! application objects, the content is flushed to stdout like other output.
//!
//! @param[in] control the target
//! @param[in] value the new content of the buffer
//! @param[in] size the size of the content
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_set_buffer(clingo_control_t *control, char const *value, size_t size);

//! Get the program parts to ground.
//!
//! The parts are only written if they are available. The array is valid until
//! the next call of this function in the same thread.
//!
//! @param[in] control the target
//! @param[out] parts the resulting parts (optional)
//! @param[out] size the number of parts (optional)
//! @param[out] has_value whether parts are available (optional)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_get_parts(clingo_control_t *control, clingo_part_t const **parts,
                                                        size_t *size, bool *has_value);

//! Set the program parts to ground.
//!
//! @param[in] control the target
//! @param[in] parts the parts to set
//! @param[in] size the size of the parts
//! @param[in] has_value whether parts are available
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_set_parts(clingo_control_t *control, clingo_part_t const *parts,
                                                        size_t size, bool has_value);

//! Enumeration of discardable statements.
enum clingo_discard_type_e {
    clingo_discard_type_minimize = 1, //!< discard minimize statements
    clingo_discard_type_project = 2,  //!< discard project statements
};
//! Corresponding type to ::clingo_discard_type_e.
typedef unsigned clingo_discard_type_t;

//! Discard the statements of the given types.
//!
//! @param[in] control the target control
//! @param[in] type what to discard (a bitset of ::clingo_discard_type_e)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_discard(clingo_control_t *control, clingo_discard_type_t type);

//! Interrupt the running search.
//!
//! It is generally better to use clingo_solve_handle_cancel(). This function
//! is thread-safe.
//!
//! @param[in] control the target
CLINGO_VISIBILITY_DEFAULT void clingo_control_interrupt(clingo_control_t *control);

//! @}

#ifdef __cplusplus
}
#endif

#endif
