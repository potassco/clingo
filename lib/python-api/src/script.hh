#pragma once

#include <Python.h>

#include <clingo/script.h>

namespace PyClingo {

//! Create the main python script to be registered from C.
auto create_python(clingo_script_t *script, void **data) -> bool;

//! Create the clingo.script module with its own types and functions (first registration phase).
auto create_script(PyObject *parent) -> PyObject *;
//! Store the types of other modules in the state of the clingo.script module (second registration phase).
auto link_script(PyObject *mod) -> bool;

} // namespace PyClingo
