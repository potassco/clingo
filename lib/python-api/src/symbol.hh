#pragma once

#include "core.hh"

#include <clingo/symbol.h>

namespace PyClingo {

//! Create the clingo.symbol module with its own types and functions (first registration phase).
auto create_symbol(PyObject *parent) -> PyObject *;
//! Store the types of other modules in the state of the clingo.symbol module (second registration phase).
auto link_symbol(PyObject *mod) -> bool;

auto py_symbol_type() -> PyObject *;
//! Create a symbol object for a symbol created with the given library.
//!
//! The serial number of the library is only used to detect mixing objects of
//! different libraries (see py_library_check) and may be 0.
auto py_symbol_new(PyObject *type, uint64_t serial, clingo_symbol_t sym, bool acquire) -> PyObject *;
//! Get the symbol of a symbol object to be used with the given library.
//!
//! The serial number of the library may be 0 to skip checking whether the
//! symbol belongs to it.
auto py_symbol_get(PyObject *type, uint64_t serial, PyObject *obj, clingo_symbol_t *sym) -> bool;
//! Like py_symbol_get but returns 0 without setting an error if the object is not a symbol.
auto py_symbol_check(PyObject *type, uint64_t serial, PyObject *obj, clingo_symbol_t *sym) -> int;

} // namespace PyClingo
