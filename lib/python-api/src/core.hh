#pragma once

#include "util.hh" // IWYU pragma: keep

#include <clingo/core.h>

#include <string_view>

namespace PyClingo {

//! Store the current Python error as a clingo error and return false.
//!
//! The message includes the traceback. If no Python error is set, a runtime
//! error with the fallback message is stored.
auto store_python_error(std::string_view fallback) -> bool;

//! Raise the current clingo error as a Python error.
void raise_python_error();

//! Raise the current clingo error as a Python error and return nullptr.
auto py_handle_error() -> std::nullptr_t;

//! Report an error to stderr.
//!
//! An error is reported if res is false or the code indicates an error and a
//! clingo error is set.
auto report_main_error(bool res, int code, clingo_string_t name) -> bool;

//! Create the clingo.core module with its own types and functions (first registration phase).
auto create_core(PyObject *parent) -> PyObject *;

// C API to access the mapping views (see collection.hh).

//! Get the type of keys views (new reference).
auto py_keys_view_type() -> PyObject *;

//! Get the type of values views (new reference).
auto py_values_view_type() -> PyObject *;

//! Get the type of items views (new reference).
auto py_items_view_type() -> PyObject *;

//! Get collections.abc.Set from the state of the clingo.core module owning the type (borrowed reference).
auto py_set_abc(PyTypeObject *type) -> PyObject *;

//! Get collections.abc.Mapping from the state of the clingo.core module owning the type (borrowed reference).
auto py_mapping_abc(PyTypeObject *type) -> PyObject *;

// C API to access `clingo.core.Library` objects.
//
// NOTE: Library objects release their clingo library in tp_dealloc and not in
// tp_clear so that objects in reference cycles with the library (e.g., scripts
// holding symbols) are released before the clingo library is freed.

//! Get the `clingo.core.Library` type (new reference).
auto py_library_type() -> PyObject *;

//! Get the clingo library of a `clingo.core.Library` object.
//!
//! Returns nullptr with a Python error set if the object is not a library or
//! has been invalidated.
auto py_library_get(PyObject *type, PyObject *obj) -> clingo_lib_t *;

//! Get the serial number of the library of a `clingo.core.Library` object.
//!
//! Returns 0 if the library object has been invalidated (see
//! py_library_check). No error is set.
auto py_library_serial(PyObject *library) -> uint64_t;

//! Check that an object created with the library with serial number actual can
//! be used with the library with serial number expected.
//!
//! Objects created with different libraries must not be mixed. Python objects
//! store the serial number of the library they were created with (see
//! clingo_lib_get_serial) to detect this. Either serial number may be 0, in
//! which case the check succeeds.
//!
//! Returns false with a Python error set if the libraries differ.
auto py_library_check(uint64_t expected, uint64_t actual, char const *what) -> bool;

//! Get the `clingo.core.Library` object for a `clingo_lib_t` object.
//!
//! Each clingo library is represented by at most one library object, which is
//! registered as its owner. If there is one, it is returned. Otherwise, Python
//! attaches itself to the library: a non-owning library object is created and
//! registered. The clingo library keeps it alive and invalidates it when it is
//! released.
//!
//! Returns a new reference or nullptr with a Python error set.
auto py_library_attach(PyObject *type, clingo_lib_t *lib) -> PyObject *;

//! Keep the given object alive as long as the library object.
//!
//! The reference is visible to the garbage collector. Returns false with a
//! Python error set on failure.
auto py_library_keep(PyObject *type, PyObject *library, PyObject *obj) -> bool;

// C API to pass `clingo.core.Logger` objects to clingo.
//
// Objects passing a logger object to clingo have to keep it alive as long as
// their clingo object and release the clingo object first (see core.cc).

//! Get the clingo logger of a logger object.
//!
//! The type is the `clingo.core.Library` type to access the core module. For
//! None, the clingo logger is set to nullptr, for which clingo uses a default
//! logger. The clingo logger is borrowed from the logger object.
//!
//! Returns false with a Python error set on failure.
auto py_logger_get(PyObject *type, PyObject *logger, clingo_logger_t **out) -> bool;

//! Create a logger object for the given clingo logger.
//!
//! The type is the `clingo.core.Library` type to access the core module. The
//! logger object acquires a reference to the clingo logger.
//!
//! Returns a new reference or nullptr with a Python error set.
auto py_logger_wrap(PyObject *type, clingo_logger_t *logger) -> PyObject *;

// C API to access `clingo.core.Location` objects.

//! Get the `clingo.core.Location` type (new reference).
auto py_location_type() -> PyObject *;

//! Create a location object holding a copy of the given location.
//!
//! The serial number is the one of the library the location was created with
//! (see py_library_check) and may be 0. Returns a new reference or nullptr
//! with a Python error set.
auto py_location_new(PyObject *type, uint64_t serial, clingo_location_t const *loc) -> PyObject *;

//! Get the clingo location of a `clingo.core.Location` object.
//!
//! The location is owned by the object. Returns nullptr with a Python error
//! set if the object is not a location or was created with a library other
//! than the one with the given serial number (which may be 0 to skip the
//! check).
auto py_location_get(PyObject *type, uint64_t serial, PyObject *obj) -> clingo_location_t const *;

} // namespace PyClingo
