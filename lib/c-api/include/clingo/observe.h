#ifndef CLINGO_OBSERVE_H
#define CLINGO_OBSERVE_H

#include <clingo/base.h>
#include <clingo/core.h>
#include <clingo/shared.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct clingo_control clingo_control_t;

//! @example observe.c
//! The example shows how to inspect the ground program and how to write it in
//! aspif format.
//!
//! ## Output ##
//!
//! ~~~~~~~~~~~~
//! ./observe
//! external: 3 false
//! rule: {1} :- .
//! rule: 2 :- 1.
//! minimize: priority=0 1*2
//! aspif:
//! asp 2 0 0 incremental
//! 5 3 2
//! 1 1 1 1 0 0
//! 1 0 1 2 0 1 1
//! 2 0 1 2 1
//! 4 0 1 1 a
//! 4 0 2 1 b
//! 4 0 3 1 c
//! 0
//! ~~~~~~~~~~~~
//!
//! ## Code ##

//! @addtogroup c_observe
//! @{

//! Available write modes for aspif files (bitset).
//!
//! Note that the preamble flag preamble_auto toggles the
enum clingo_write_aspif_mode_e {
    clingo_write_aspif_mode_preamble = 1,      //!< Write preamble.
    clingo_write_aspif_mode_preamble_auto = 2, //!< Write preamble for newly created files.
    clingo_write_aspif_mode_append = 4,        //!< Append to an existing file (or create it).
    clingo_write_aspif_mode_preprocess = 8,    //!< Whether to preprocess the program before writing.
    clingo_write_aspif_mode_symbols = 16,      //!< Whether to write symbols in a structured format.
};
//! Corresponding type to ::clingo_write_aspif_mode_e.
typedef unsigned clingo_write_aspif_mode_t;

//! An instance of this struct has to be registered with a solver to observe
//! ground directives as they are passed to the solver.
//!
//! @note This interface is closely modeled after the aspif format.
//! For more information, please refer to the specification of the aspif format.
//!
//! Not all callbacks have to be implemented and can be set to NULL if not
//! needed. If one of the callbacks in the struct fails, inspection is stopped.
//!
//! @see clingo_control_register_observer()
typedef struct clingo_observer {
    //! Called once in the beginning.
    //!
    //! If the incremental flag is true, there can be multiple calls to @ref clingo_control_solve().
    //!
    //! @param[in] incremental whether the program is incremental
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*init_program)(bool incremental, void *data);
    //! Marks the beginning of a block of directives passed to the solver.
    //!
    //! @see @ref end_step
    //!
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*begin_step)(void *data);
    //! Marks the end of a block of directives passed to the solver.
    //!
    //! This function is called before solving starts.
    //!
    //! @see @ref begin_step
    //!
    //! @param[in] base the base of the program
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*end_step)(clingo_base_t const *base, void *data);

    //! Observe rules passed to the solver.
    //!
    //! @param[in] choice determines if the head is a choice or a disjunction
    //! @param[in] head the head atoms
    //! @param[in] head_size the number of atoms in the head
    //! @param[in] body the body literals
    //! @param[in] body_size the number of literals in the body
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*rule)(bool choice, clingo_atom_t const *head, size_t head_size, clingo_literal_t const *body,
                 size_t body_size, void *data);
    //! Observe weight rules passed to the solver.
    //!
    //! @param[in] choice determines if the head is a choice or a disjunction
    //! @param[in] head the head atoms
    //! @param[in] head_size the number of atoms in the head
    //! @param[in] lower_bound the lower bound of the weight rule
    //! @param[in] body the weighted body literals
    //! @param[in] body_size the number of weighted literals in the body
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*weight_rule)(bool choice, clingo_atom_t const *head, size_t head_size, clingo_weight_t lower_bound,
                        clingo_weighted_literal_t const *body, size_t body_size, void *data);
    //! Observe minimize constraints (or weak constraints) passed to the solver.
    //!
    //! @param[in] priority the priority of the constraint
    //! @param[in] literals the weighted literals whose sum to minimize
    //! @param[in] size the number of weighted literals
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*minimize)(clingo_weight_t priority, clingo_weighted_literal_t const *literals, size_t size, void *data);
    //! Observe projection directives passed to the solver.
    //!
    //! @param[in] atoms the atoms to project on
    //! @param[in] size the number of atoms
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*project)(clingo_atom_t const *atoms, size_t size, void *data);
    //! Observe external statements passed to the solver.
    //!
    //! @param[in] atom the external atom
    //! @param[in] type the type of the external statement
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*external)(clingo_atom_t atom, clingo_external_type_t type, void *data);
    //! Observe assumption directives passed to the solver.
    //!
    //! @param[in] literals the literals to assume (positive literals are true and negative literals false for the next
    //! solve call)
    //! @param[in] size the number of atoms
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*assume)(clingo_literal_t const *literals, size_t size, void *data);
    //! Observe heuristic directives passed to the solver.
    //!
    //! @param[in] atom the target atom
    //! @param[in] type the type of the heuristic modification
    //! @param[in] weight the heuristic weight
    //! @param[in] priority the heuristic priority
    //! @param[in] condition the condition under which to apply the heuristic modification
    //! @param[in] size the number of atoms in the condition
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*heuristic)(clingo_atom_t atom, clingo_heuristic_type_t type, int weight, unsigned priority,
                      clingo_literal_t const *condition, size_t size, void *data);
    //! Observe edge directives passed to the solver.
    //!
    //! @param[in] node_u the start vertex of the edge
    //! @param[in] node_v the end vertex of the edge
    //! @param[in] condition the condition under which the edge is part of the graph
    //! @param[in] size the number of atoms in the condition
    //! @param[in] data user data for the callback
    //! @return whether the call was successful
    bool (*acyc_edge)(int node_u, int node_v, clingo_literal_t const *condition, size_t size, void *data);
} clingo_observer_t;

//! Get an observer to inspect the ground program.
//!
//! Note that the system only maintains the ground program from the current
//! grounding step. Ground programs from previous steps are discarded when
//! calling clingo_control_solve().
//!
//! The program has to be solved; if it is converted, the call fails with
//! ::clingo_result_runtime.
//!
//! @param[in] control the control object
//! @param[in] observer the observer to use
//! @param[in] data user data for the observer
//! @param[in] preprocess whether to preprocess the program first
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_observe(clingo_control_t *control, clingo_observer_t const *observer,
                                                      void *data, bool preprocess);

//! Write the current logic program in aspif format to a file.
//!
//! If the path size is zero, clingo's internal output buffer is used instead
//! of writing to a file. The buffer content can be accessed via
//! clingo_control_buffer(). In auto mode, the preamble is written only if the
//! buffer is currently empty. In application mode, the buffer is printed to
//! stdout and cleared after each major operation like grounding, so the
//! preamble flag should be set explicitly in this case.
//!
//! The program has to be solved; if it is converted, the call fails with
//! ::clingo_result_runtime.
//!
//! @param[in] control the target control
//! @param[in] path the path to the file to write to
//! @param[in] size the size of the path
//! @param[in] mode control how to write (a bitset of ::clingo_write_aspif_mode_e)
//! @return whether the call was successful
CLINGO_VISIBILITY_DEFAULT bool clingo_control_write_aspif(clingo_control_t *control, char const *path, size_t size,
                                                          clingo_write_aspif_mode_t mode);

//! @}

#ifdef __cplusplus
}
#endif

#endif
