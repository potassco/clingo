#ifndef CLINGO_SCRIPT_H
#define CLINGO_SCRIPT_H

#include <clingo/control.h>
#include <clingo/core.h>
#include <clingo/symbol.h>

#ifdef __cplusplus
extern "C" {
#endif

//! @addtogroup c_script
//! @{

//! Custom scripting language to run functions during grounding.
typedef struct clingo_script {
    //! Evaluate the given source code.
    //! @param[in] code the code to evaluate
    //! @param[in] data user data as given when registering the script
    //! @return whether the function call was successful
    bool (*execute)(char const *code, size_t size, void *data);
    //! Call the function with the given name and arguments.
    //! @param[in] lib library object
    //! @param[in] name the name of the function
    //! @param[in] arguments the arguments to the function
    //! @param[in] arguments_size the number of arguments
    //! @param[in] symbol_callback callback to return a pool of symbols
    //! @param[in] symbol_callback_data user data for the symbol callback
    //! @param[in] data user data as given when registering the script
    //! @return whether the function call was successful
    bool (*call)(clingo_lib_t *lib, clingo_location_t const *loc, char const *name, size_t name_size,
                 clingo_symbol_t const *arguments, size_t arguments_size, clingo_symbol_callback_t symbol_callback,
                 void *symbol_callback_data, void *data);
    //! Check if the given function is callable.
    //! @param[in] name the name of the function
    //! @param[in] arguments the number of arguments
    //! @param[out] result whether the function is callable
    //! @param[in] data user data as given when registering the script
    //! @return whether the function call was successful
    bool (*callable)(char const *name, size_t size, size_t arguments, bool *result, void *data);
    //! Run the main function.
    //! @param[in] control the control object to pass to the main function
    //! @param[in] data user data as given when registering the script
    //! @return whether the function call was successful
    bool (*main)(clingo_lib_t *lib, clingo_control_t *control, void *data);
    //! Get the name of the script.
    //! @return the name of the script.
    void (*name)(void *data, clingo_string_t *name);
    //! Get the version of the script.
    //! @return the version of the script.
    void (*version)(void *data, clingo_string_t *version);
    //! This function is called once when the script is deleted.
    //! @param[in] data user data as given when registering the script
    void (*free)(void *data);
} clingo_script_t;

//! Add a custom scripting language to a library object.
//!
//! The name and execute callbacks of the script must not be NULL. The library
//! takes ownership of the user data, which is freed via the free callback of
//! the script (if not NULL) also if the function fails.
//!
//! @param[in] lib the library object to register the script with
//! @param[in] script struct with functions implementing the language
//! @param[in] data user data to pass to callbacks in the script
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_invalid if a script with the same name has already been registered
CLINGO_VISIBILITY_DEFAULT bool clingo_script_register(clingo_lib_t *lib, clingo_script_t const *script, void *data);

//! @}

#ifdef __cplusplus
}
#endif

#endif
