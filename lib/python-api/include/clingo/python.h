#ifndef CLINGO_PYTHON_H
#define CLINGO_PYTHON_H

#include <clingo/core.h>

#ifdef CLINGO_NO_VISIBILITY
#define CLINGO_PYTHON_VISIBILITY_DEFAULT
#elif defined _WIN32 || defined __CYGWIN__
#ifdef CLINGO_BUILD_PYTHON_LIBRARY
#define CLINGO_PYTHON_VISIBILITY_DEFAULT __declspec(dllexport)
#else
#define CLINGO_PYTHON_VISIBILITY_DEFAULT __declspec(dllimport)
#endif
#elif __GNUC__ >= 4
#define CLINGO_PYTHON_VISIBILITY_DEFAULT __attribute__((visibility("default")))
#else
#define CLINGO_PYTHON_VISIBILITY_DEFAULT
#endif

#ifdef __cplusplus
extern "C" {
#endif

// NOLINTBEGIN(modernize-*,cppcoreguidelines-macro-usage,performance-enum-size)

//! @file clingo/python.h
//! Support for Python scripts in applications.
//!
//! The function in this header is not part of the clingo library. It is
//! provided by the clingo-python library.

//! @addtogroup c_script
//! @{

//! Add support for Python scripts to a library object.
//!
//! The Python interpreter is initialized when the first script is executed and
//! finalized together with the library object. The function is meant for
//! applications that do not run Python themselves. It can only succeed once per
//! process.
//!
//! @note Depending on how clingo was built, the library loads Python on demand.
//! In this case, applications do not depend on Python but Python and the Python
//! plugin of clingo have to be installed to execute scripts. For example, this
//! applies to the conda packages, where applications have to depend on the
//! packages python-clingo and libpython.
//!
//! @param[in] lib the library object to register the script with
//! @return whether the call was successful; might set one of the following error codes:
//! - ::clingo_result_bad_alloc
//! - ::clingo_result_invalid if the library object is invalid or already has a script called python
//! - ::clingo_result_logic if the function has already been called successfully
CLINGO_PYTHON_VISIBILITY_DEFAULT bool clingo_register_python(clingo_lib_t *lib);

//! @}

// NOLINTEND(modernize-*,cppcoreguidelines-macro-usage,performance-enum-size)

#ifdef __cplusplus
}
#endif

#endif
