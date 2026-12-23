#ifndef CLINGO_THEORY_H
#define CLINGO_THEORY_H

#include <clingo/app.h>
#include <clingo/ast.h>
#include <clingo/core.h>
#include <clingo/stats.h>
#include <clingo/symbol.h>

#ifdef __cplusplus
extern "C" {
#endif

//! @example theory.c
//! The example shows a partial theory implementation.
//!
//! Only some of the callbacks of ::clingo_theory_t are implemented. The theory
//! is passed to clingo_control_main() to use it for solving.
//!
//! ## Output ##
//!
//! ~~~~~~~~~~~~
//! $ ./theory
//! theory counter version 1.0.0
//! models counted by theory: 7
//! ~~~~~~~~~~~~
//!
//! ## Code ##

//! @addtogroup c_theory
//! @{

//! The available value types.
enum clingo_theory_value_type_e {
    //! An integer value.
    clingo_theory_value_type_int = 0,
    //! A double value.
    clingo_theory_value_type_double = 1,
    //! A symbol value.
    clingo_theory_value_type_symbol = 2,
};
//! Corresponding type to clingo_theory_value_type.
typedef int clingo_theory_value_type_t;
//! A struct to hold values assigned by a theory.
typedef struct clingo_theory_value {
    //! The type of the value.
    clingo_theory_value_type_t type;
    union {
        //! The integer value.
        int int_number;
        //! The double value.
        double double_number;
        //! The symbolic value.
        clingo_symbol_t symbol;
    };
} clingo_theory_value_t;

//! A callback to rewrite asts.
typedef bool (*clingo_theory_ast_callback_t)(clingo_ast_t *ast, void *data);

//! A theory object to extend solving.
//!
//! Callbacks that are not implemented are set to NULL. Clingo then skips the
//! corresponding step. Functions that need the result of a missing callback,
//! for example, to inspect assignments, are not available for the theory.
typedef struct clingo_theory {
    //! Get the name and version of the theory.
    //!
    //! @param[in] self the self pointer
    //! @param[out] name the name of the theory (optional)
    //! @param[out] major the major version component (optional)
    //! @param[out] minor the minor version component (optional)
    //! @param[out] revision the revision version component (optional)
    //! @param[out] hash the commit hash of the theory (optional)
    //! @return whether the call was successful
    bool (*info)(void *self, clingo_string_t *name, int *major, int *minor, int *revision, clingo_string_t *hash);
    //! Destroy the theory.
    //!
    //! @param[in] self the self pointer
    void (*destroy)(void *self);
    //! Register the theory with the given control object.
    //!
    //! A theory might register propagators or add theory definitions here.
    //!
    //! @param[in] self the self pointer
    //! @param[in] control the control object
    //! @return whether the call was successful
    bool (*register_theory)(void *self, clingo_control_t *control);
    //! Rewrite the given ast for the theory.
    //!
    //! A theory might rewrite theory atoms.
    //!
    //! @param[in] self the self pointer
    //! @param[in] statement the statement to rewrite
    //! @param[in] callback the callback to pass rewritten statements to
    //! @param[in] data the user data for the callback
    //! @return whether the call was successful
    bool (*rewrite_ast)(void *self, clingo_ast_t *statement, clingo_theory_ast_callback_t callback, void *data);
    //! Prepare the theory.
    //!
    //! Must be called between ground and solve. If the theory is passed to
    //! clingo_control_main(), this happens automatically for each solve call.
    //!
    //! The function can ground, extend the program, register propagators, and
    //! change the configuration. It must not solve.
    //!
    //! @param[in] self the self pointer
    //! @param[in] control the control object
    //! @return whether the call was successful
    bool (*prepare)(void *self, clingo_control_t *control);
    //! Run a custom search in place of a single solve call (optional).
    //!
    //! This can be used, for example, to implement an optimization algorithm
    //! issuing multiple ground and solve calls. The function is only meant to be
    //! called by clingo_control_main(), which calls it after grounding the
    //! program. The theory is prepared and receives models and statistics during
    //! the solve calls of the search. Hence, it has not necessarily been
    //! prepared when the function is called.
    //!
    //! The function is neither called in the incremental mode nor for solve
    //! calls issued by scripts. A theory that cannot be used without its custom
    //! search should raise an error in its prepare callback if it is called
    //! while the search is not running.
    //!
    //! If clingo_solve_handle_get() fails because a signal or time limit stopped
    //! the search, the function should pass on the error unchanged;
    //! clingo_control_main() then succeeds.
    //!
    //! If the theory does not run a search, for example, because it has not
    //! been enabled via an option, it sets handled to false. In this case, the
    //! caller solves the program.
    //!
    //! @param[in] self the self pointer
    //! @param[in] control the control object
    //! @param[out] handled whether the theory ran a search
    //! @return whether the call was successful
    bool (*solve)(void *self, clingo_control_t *control, bool *handled);
    //! Register the theory's options with the given application options object.
    //!
    //! @param[in] self the self pointer
    //! @param[in] control the options object
    //! @return whether the call was successful
    bool (*register_options)(void *self, clingo_options_t *options);
    //! Validate the options of the theory.
    //!
    //! @param[in] self the self pointer
    //! @return whether the call was successful
    bool (*validate_options)(void *self);
    //! Inform the theory that a model has been found.
    //!
    //! @param[in] self the self pointer
    //! @param[in] model the current model
    //! @return whether the call was successful
    bool (*on_model)(void *self, clingo_model_t *model);
    //! Add the theory's statistics to the given maps.
    //!
    //! @param[in] self the self pointer
    //! @param[in] stats the statistics object
    //! @return whether the call was successful
    bool (*on_stats)(void *self, clingo_stats_t *stats);
    //! Get the integer index of a symbol assigned by the theory when a model is found.
    //!
    //! Using indices allows for efficient retrieval of values.
    //!
    //! @param[in] self the self pointer
    //! @param[in] symbol the symbol to lookup
    //! @param[out] index the resulting index (optional)
    //! @param[out] found whether the symbol has been found (optional)
    //! @return whether the call was successful
    bool (*lookup_symbol)(void *self, clingo_symbol_t symbol, size_t *index, bool *found);
    //! Get the next index that has a value.
    //!
    //! If init is true, an index to the first value in the assignment is
    //! returned and the value of init is set to false.
    //!
    //! The returned index has a value if has_value is true. Otherwise,
    //! iteration must be stopped.
    //!
    //! @param[in] self the self pointer
    //! @param[in] thread_id the thread that holds the assignment
    //! @param[inout] init whether to advance or initialize the index
    //! @param[out] index the resulting index
    //! @param[out] has_value whether the index has a value
    //! @return whether the call was successful
    bool (*assignment_next)(void *self, uint32_t thread_id, bool *init, size_t *index, bool *has_value);
    //! Get the value assigned to the given index.
    //!
    //! Note that the caller of this function is responsible to release symbols.
    //!
    //! @param[in] self the self pointer
    //! @param[in] thread_id the thread that holds the assignment
    //! @param[in] index the index to lookup
    //! @param[out] symbol the resulting symbol (optional)
    //! @param[out] value the resulting value (optional)
    //! @param[out] has_value whether the index has a value (optional)
    //! @return whether the call was successful
    bool (*assignment_get_value)(void *self, uint32_t thread_id, size_t index, clingo_symbol_t *symbol,
                                 clingo_theory_value_t *value, bool *has_value);

    //! The userdata for the first value to the callbacks in this struct.
    void *self;
} clingo_theory_t;

//! @}

#ifdef __cplusplus
}
#endif

#endif
