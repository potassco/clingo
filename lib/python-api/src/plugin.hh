#pragma once

#include <clingo/script.h>

#ifdef _WIN32
#define CLINGO_PLUGIN_EXPORT __declspec(dllexport)
#else
#define CLINGO_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

//! Prepare Python and get the script for executing Python code.
//!
//! The function must be called at most once and before the Python interpreter
//! is initialized. The caller has to free the data with the script's free
//! callback.
extern "C" CLINGO_PLUGIN_EXPORT auto clingo_python_plugin(clingo_script_t *script, void **data) -> bool;
