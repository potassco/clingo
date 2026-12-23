#pragma once

#include <Python.h>

#include <clingo/theory.h>

#include <cstdint>

namespace PyClingo {

//! Get the `clingo.theory.Theory` type (new reference).
auto py_theory_type() -> PyObject *;

//! Get the clingo theory of a `clingo.theory.Theory` object.
//!
//! The theory lives as long as the object. Returns nullptr with a Python error
//! set if the object is not an initialized theory of the given type or if it
//! belongs to a library other than the one with the given serial number (see
//! py_library_check).
auto py_theory_get(PyObject *type, uint64_t serial, PyObject *obj) -> clingo_theory_t const *;

//! Create the clingo.theory module with its own types and functions (first registration phase).
auto create_theory(PyObject *parent) -> PyObject *;
//! Store the types of other modules in the state of the clingo.theory module (second registration phase).
auto link_theory(PyObject *mod) -> bool;

} // namespace PyClingo
