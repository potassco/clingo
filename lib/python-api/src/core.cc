#define PY_SSIZE_T_CLEAN

#include "core.hh"
#include "collection.hh"
#include "util.hh"

#include <array>
#include <cmath>
#include <cstdio>
#include <new>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace PyClingo {

auto py_handle_error() -> std::nullptr_t {
    raise_python_error();
    return nullptr;
}

auto report_main_error(bool res, int code, clingo_string_t name) -> bool {
    // NOLINTNEXTLINE
    if (!res || (code & 65) == 65 || (code & 33) == 33) {
        clingo_string_t str;
        clingo_result_t rc = clingo_result_success;
        clingo_get_error(&rc, &str);
        if (rc != clingo_result_success) {
            fprintf(stderr, "*** ERROR: (%.*s): %.*s\n", static_cast<int>(name.size), name.data,
                    static_cast<int>(str.size), str.data);
        }
        return false;
    }
    return true;
}

namespace {

auto exc_str(PyObject *ptype, PyObject *pvalue, PyObject *ptrace) -> PyObject * {
    auto mod = steal(PyImport_ImportModule("traceback"));
    if (mod.get() == nullptr) {
        return nullptr;
    }
    auto te = steal(PyObject_CallMethod(mod.get(), "TracebackException", "OOO", ptype != nullptr ? ptype : Py_None,
                                        pvalue != nullptr ? pvalue : Py_None, ptrace != nullptr ? ptrace : Py_None));
    if (te.get() == nullptr) {
        return nullptr;
    }

    auto only_it = steal(PyObject_CallMethod(te.get(), "format_exception_only", nullptr));
    if (only_it.get() == nullptr) {
        return nullptr;
    }
    auto only = steal(PySequence_List(only_it.get()));
    if (only.get() == nullptr) {
        return nullptr;
    }

    // Chain and traceback; the final exception line(s) come last.
    auto full_it = steal(PyObject_CallMethod(te.get(), "format", nullptr));
    if (full_it.get() == nullptr) {
        return nullptr;
    }
    auto full = steal(PySequence_List(full_it.get()));
    if (full.get() == nullptr) {
        return nullptr;
    }

    auto n_only = PyList_Size(only.get());
    auto n_full = PyList_Size(full.get());
    if (n_only < 0 || n_full < 0) {
        return nullptr;
    }

    // Drop the trailing exception line(s) from the full output: they are
    // already on top.
    auto rest = steal(PyList_GetSlice(full.get(), 0, n_full > n_only ? n_full - n_only : 0));
    if (rest.get() == nullptr) {
        return nullptr;
    }
    auto all = steal(PySequence_Concat(only.get(), rest.get()));
    if (all.get() == nullptr) {
        return nullptr;
    }

    auto sep = steal(PyUnicode_FromString(""));
    if (sep.get() == nullptr) {
        return nullptr;
    }
    return PyUnicode_Join(sep.get(), all.get());
}

} // namespace

auto store_python_error(std::string_view fallback) -> bool {
    if (PyErr_Occurred() == nullptr) {
        clingo_set_error(clingo_result_runtime, fallback.data(), fallback.size());
        return false;
    }

    auto code = clingo_result_runtime;
    if (PyErr_ExceptionMatches(PyExc_ValueError) != 0) {
        code = clingo_result_invalid;
    } else if (PyErr_ExceptionMatches(PyExc_IndexError) != 0) {
        code = clingo_result_range;
    } else if (PyErr_ExceptionMatches(PyExc_MemoryError) != 0) {
        code = clingo_result_bad_alloc;
    }

    auto ptype = PyGuard{nullptr};
    auto pvalue = PyGuard{nullptr};
    auto ptrace = PyGuard{nullptr};
    PyErr_Fetch(&ptype.get(), &pvalue.get(), &ptrace.get());
    PyErr_NormalizeException(&ptype.get(), &pvalue.get(), &ptrace.get());

    auto str = steal(exc_str(ptype.get(), pvalue.get(), ptrace.get()));
    std::string_view msg = fallback;
    if (str.get() != nullptr) {
        Py_ssize_t n = 0;
        auto const *u = PyUnicode_AsUTF8AndSize(str.get(), &n);
        if (u != nullptr) {
            msg = {u, static_cast<size_t>(n)};
        } else {
            PyErr_Clear();
        }
    } else {
        PyErr_Clear();
    }
    return clingo_set_error(code, msg.data(), msg.size());
}

void raise_python_error() {
    clingo_result_t code = clingo_result_success;
    clingo_string_t msg;
    clingo_get_error(&code, &msg);
    PyObject *exc_type = PyExc_RuntimeError;
    switch (code) {
        case clingo_result_invalid: {
            exc_type = PyExc_ValueError;
            break;
        }
        case clingo_result_range: {
            exc_type = PyExc_IndexError;
            break;
        }
        case clingo_result_bad_alloc: {
            exc_type = PyExc_MemoryError;
            break;
        }
        default: {
            break;
        }
    }

    auto s = steal(PyUnicode_FromStringAndSize(msg.data, static_cast<Py_ssize_t>(msg.size)));
    if (s.get() != nullptr) {
        PyErr_SetObject(exc_type, s.get());
    } else {
        PyErr_SetString(exc_type, "no message");
    }
}

namespace {

// The core module wraps clingo libraries, positions, and locations.
//
// Each clingo library is represented by at most one library object, which is
// registered as its owner. Library objects created from Python own their
// clingo library. Non-owning library objects are created for clingo libraries
// passed to Python (see py_library_attach()); the clingo library keeps them
// alive and invalidates them via a finalizer when it is released.
//
// A logger object owns a reference to its clingo logger and its output
// function. The clingo logger only borrows the output function (see
// LoggerOutput), so that the garbage collector sees all references to it.
// Objects passing a logger object to clingo, like control objects, keep it
// alive and release their clingo object first. If a logger object is
// destroyed while its clingo logger is still in use, the output is detached
// and messages are printed to stderr.

struct CoreModuleState {
    PyObject *message_code_enum{nullptr};
    //! The clingo.core.Note named tuple.
    PyObject *note_type{nullptr};
    //! The clingo.core.Message named tuple.
    PyObject *message_type{nullptr};
    //! The types used by output functions of loggers (see LoggerTypes).
    PyObject *logger_types{nullptr};
    PyObject *logger_type{nullptr};
    PyObject *library_type{nullptr};
    PyObject *position_type{nullptr};
    PyObject *location_type{nullptr};
    PyObject *keys_view_type{nullptr};
    PyObject *values_view_type{nullptr};
    PyObject *items_view_type{nullptr};
    //! The collections.abc.Set class (used by the views).
    PyObject *set_abc{nullptr};
    //! The collections.abc.Mapping class (used by mappings).
    PyObject *mapping_abc{nullptr};
    //! The address of this member is the tag under which library objects are registered as owners.
    char owner_tag{0};
};

constexpr auto state_members = std::array{
    &CoreModuleState::message_code_enum, &CoreModuleState::note_type,       &CoreModuleState::message_type,
    &CoreModuleState::logger_types,      &CoreModuleState::logger_type,     &CoreModuleState::library_type,
    &CoreModuleState::position_type,     &CoreModuleState::location_type,   &CoreModuleState::keys_view_type,
    &CoreModuleState::values_view_type,  &CoreModuleState::items_view_type, &CoreModuleState::set_abc,
    &CoreModuleState::mapping_abc,
};

struct PyLibraryObject {
    PyObject_HEAD
    clingo_lib_t *lib;
    //! The owner tag of the module (stored because the module state is unavailable at shutdown).
    void const *tag;
    //! Objects that have to live as long as the library object (e.g., scripts).
    PyObject *keep;
    //! Whether the object holds a reference to its clingo library.
    bool owns;
};

struct PyPositionObject {
    PyObject_HEAD
    clingo_position_t const *pos;
    //! The serial number of the library the position was created with (see py_library_check).
    uint64_t serial;
};

struct PyLocationObject {
    PyObject_HEAD
    clingo_location_t const *loc;
    //! The serial number of the library the location was created with (see py_library_check).
    uint64_t serial;
};

//! The default minimum number of symbols created before an automatic garbage
//! collection.
constexpr size_t default_gc_minimum = 65536;

//! The default message limit of loggers.
constexpr size_t default_message_limit = 25;

// casts and module state

auto library_cast(PyObject *obj) -> PyLibraryObject * {
    return reinterpret_cast<PyLibraryObject *>(obj);
}

auto position_cast(PyObject *obj) -> PyPositionObject * {
    return reinterpret_cast<PyPositionObject *>(obj);
}

auto location_cast(PyObject *obj) -> PyLocationObject * {
    return reinterpret_cast<PyLocationObject *>(obj);
}

auto get_state(PyObject *module) -> CoreModuleState * {
    auto *state = static_cast<CoreModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "core module state is unavailable");
        return nullptr;
    }
    return state;
}

auto get_state_from_type(PyTypeObject *type) -> CoreModuleState * {
    auto *state = static_cast<CoreModuleState *>(PyType_GetModuleState(type));
    if (state == nullptr) {
        if (PyErr_Occurred() == nullptr) {
            PyErr_SetString(PyExc_RuntimeError, "core module state is unavailable");
        }
        return nullptr;
    }
    return state;
}

auto state_of(PyObject *self) -> CoreModuleState * {
    return get_state_from_type(Py_TYPE(self));
}

auto alloc_object(PyObject *type) -> PyObject * {
    return PyType_GenericAlloc(reinterpret_cast<PyTypeObject *>(type), 0);
}

auto check_type(PyObject *type, PyObject *obj, char const *msg) -> bool {
    if (PyObject_TypeCheck(obj, reinterpret_cast<PyTypeObject *>(type)) == 0) {
        PyErr_SetString(PyExc_TypeError, msg);
        return false;
    }
    return true;
}

auto import_core_state() -> CoreModuleState * {
    auto mod = steal(PyImport_ImportModule("clingo.core"));
    if (mod.get() == nullptr) {
        return nullptr;
    }
    auto *state = get_state(mod.get());
    // NOTE: the state stays alive because the module is kept in sys.modules
    return state;
}

auto get_type(PyObject *CoreModuleState::*member) -> PyObject * {
    auto *state = import_core_state();
    if (state == nullptr) {
        return nullptr;
    }
    auto *type = state->*member;
    if (type == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "clingo.core module is not initialized");
        return nullptr;
    }
    return Py_NewRef(type);
}

using BuilderGuard = Guard<clingo_string_builder_t *, clingo_string_builder_free>;

//! Convert an object into a Python string using the given to_string function.
template <class T> auto to_str(T obj, bool (*to_string)(T, clingo_string_builder_t *)) -> PyObject * {
    auto bld = BuilderGuard{nullptr};
    if (!clingo_string_builder_new(&bld.get()) || !to_string(obj, bld.get())) {
        return py_handle_error();
    }
    clingo_string_t str;
    if (!clingo_string_builder_string(bld.get(), &str)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(str.data, static_cast<Py_ssize_t>(str.size));
}

// logger

//! Indices of the types in the tuple of types used by logger output functions.
enum class LoggerTypes : uint8_t { code, location, note, message, size };

//! Get one of the types used by logger output functions.
auto logger_type(PyObject *types, LoggerTypes idx) -> PyObject * {
    return PyTuple_GetItem(types, static_cast<Py_ssize_t>(idx));
}

//! The output data of a clingo logger created from Python.
//!
//! The data is owned by the clingo logger and borrows the output function and
//! the tuple of types from the logger object, which detaches them before it
//! releases them.
struct LoggerOutput {
    PyObject *output{nullptr};
    PyObject *types{nullptr};
};

struct PyLoggerObject {
    PyObject_HEAD
    clingo_logger_t *logger;
    //! The output function (nullptr to print to stderr).
    PyObject *output;
    //! The types used to construct messages passed to the output function.
    PyObject *types;
    //! The output data of the clingo logger (nullptr if not created by this object).
    LoggerOutput *data;
};

auto logger_cast(PyObject *obj) -> PyLoggerObject * {
    return reinterpret_cast<PyLoggerObject *>(obj);
}

void print_stderr(clingo_message_t const *message) {
    // NOTE: a default logger prints the message like clingo does
    clingo_logger_t *logger = nullptr;
    if (clingo_logger_new(nullptr, nullptr, nullptr, 0, &logger)) {
        clingo_logger_print(logger, message);
        clingo_logger_release(logger);
        return;
    }
    clingo_clear_error();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    fprintf(stderr, "%.*s\n", static_cast<int>(message->size), message->text);
    fflush(stderr);
}

//! Convert an optional C location into a Python location or None.
auto py_location_or_none(PyObject *types, clingo_location_t const *loc) -> PyObject * {
    // NOTE: the library of the location is unknown here, so it is not checked
    return loc != nullptr ? py_location_new(logger_type(types, LoggerTypes::location), 0, loc) : Py_NewRef(Py_None);
}

//! Convert a text into a Python string replacing invalid UTF-8.
auto py_text(char const *text, size_t size) -> PyObject * {
    return PyUnicode_DecodeUTF8(text, static_cast<Py_ssize_t>(size), "replace");
}

//! Convert a C message into a clingo.core.Message.
auto py_message_new(PyObject *types, clingo_message_t const *message) -> PyObject * {
    auto notes = std::span{message->notes, message->notes_size};
    auto py_notes = steal(PyTuple_New(static_cast<Py_ssize_t>(notes.size())));
    if (py_notes.get() == nullptr) {
        return nullptr;
    }
    auto idx = Py_ssize_t{0};
    for (auto const &note : notes) {
        auto py_note_text = steal(py_text(note.text, note.size));
        auto py_note_loc = steal(py_note_text.get() != nullptr ? py_location_or_none(types, note.location) : nullptr);
        auto *py_note = py_note_loc.get() != nullptr
                            ? PyObject_CallFunctionObjArgs(logger_type(types, LoggerTypes::note), py_note_text.get(),
                                                           py_note_loc.get(), nullptr)
                            : nullptr;
        if (py_note == nullptr || PyTuple_SetItem(py_notes.get(), idx++, py_note) < 0) {
            return nullptr;
        }
    }
    auto py_code = steal(PyObject_CallFunction(logger_type(types, LoggerTypes::code), "i", message->code));
    auto py_msg_text = steal(py_code.get() != nullptr ? py_text(message->text, message->size) : nullptr);
    auto py_loc = steal(py_msg_text.get() != nullptr ? py_location_or_none(types, message->location) : nullptr);
    if (py_loc.get() == nullptr) {
        return nullptr;
    }
    return PyObject_CallFunctionObjArgs(logger_type(types, LoggerTypes::message), py_code.get(), py_msg_text.get(),
                                        py_loc.get(), py_notes.get(), nullptr);
}

void logger_output(clingo_message_t const *message, void *data) {
    // NOTE: Python objects cannot be used anymore once the interpreter is gone
    if (Py_IsInitialized() == 0) {
        print_stderr(message);
        return;
    }
    // NOTE: messages are printed to stderr while the interpreter shuts down
    auto gil = GILGuard{std::try_to_lock};
    auto *out = static_cast<LoggerOutput *>(data);
    if (!gil.owns() || out->output == nullptr) {
        print_stderr(message);
        return;
    }
    // NOTE: the output function might release the logger object
    auto output = PyGuard{Py_NewRef(out->output)};
    auto types = PyGuard{Py_NewRef(out->types)};
    // NOTE: messages might be reported while an exception is pending
    PyObject *type = nullptr;
    PyObject *value = nullptr;
    PyObject *trace = nullptr;
    PyErr_Fetch(&type, &value, &trace);
    auto py_msg = steal(py_message_new(types.get(), message));
    auto res =
        steal(py_msg.get() != nullptr ? PyObject_CallFunctionObjArgs(output.get(), py_msg.get(), nullptr) : nullptr);
    if (res.get() == nullptr) {
        PyErr_WriteUnraisable(output.get());
    }
    PyErr_Restore(type, value, trace);
}

void logger_output_free(void *data) {
    delete static_cast<LoggerOutput *>(data); // NOLINT(cppcoreguidelines-owning-memory)
}

//! Create a logger object for the given clingo logger taking over the reference (also on failure).
auto logger_new(PyObject *type, clingo_logger_t *logger) -> PyObject * {
    auto *obj = alloc_object(type);
    if (obj == nullptr) {
        clingo_logger_release(logger);
        return nullptr;
    }
    logger_cast(obj)->logger = logger;
    return obj;
}

//! Detach the output of the clingo logger from this object.
void logger_detach(PyObject *self) noexcept {
    auto *l = logger_cast(self);
    if (l->data != nullptr) {
        l->data->output = nullptr;
        l->data->types = nullptr;
        l->data = nullptr;
    }
}

auto parse_message_code(PyObject *self, PyObject *obj, clingo_message_code_t *code) -> bool {
    auto *state = state_of(self);
    if (state == nullptr) {
        return false;
    }
    auto res = PyObject_IsInstance(obj, state->message_code_enum);
    if (res < 0) {
        return false;
    }
    if (res == 0) {
        PyErr_SetString(PyExc_TypeError, "code must be a clingo.core.MessageCode");
        return false;
    }
    return parse_num(obj, code, "code");
}

//! Get an optional location from a Python object.
auto parse_location(PyObject *self, PyObject *loc, clingo_location_t const **location) -> bool {
    *location = nullptr;
    if (loc != nullptr && loc != Py_None) {
        auto *state = state_of(self);
        // NOTE: loggers are not bound to a library, so locations of any library are accepted
        *location = state != nullptr ? py_location_get(state->location_type, 0, loc) : nullptr;
        if (*location == nullptr) {
            return false;
        }
    }
    return true;
}

//! Get a string view from a Python string.
auto parse_text(PyObject *obj, char const **text, size_t *size) -> bool {
    if (PyUnicode_Check(obj) == 0) {
        PyErr_SetString(PyExc_TypeError, "text must be a str");
        return false;
    }
    Py_ssize_t len = 0;
    *text = PyUnicode_AsUTF8AndSize(obj, &len);
    *size = static_cast<size_t>(len);
    return *text != nullptr;
}

//! A message passed from Python.
//!
//! The texts and locations are borrowed from the Python objects kept alive by
//! this object.
struct PyMessage {
    clingo_message_t message{};
    std::vector<clingo_note_t> notes;
    std::vector<PyGuard> keep;
};

auto parse_notes(PyObject *self, PyObject *obj, PyMessage *msg) -> bool {
    if (obj == nullptr || obj == Py_None) {
        return true;
    }
    auto it = steal(PyObject_GetIter(obj));
    if (it.get() == nullptr) {
        return false;
    }
    while (true) {
        auto item = steal(PyIter_Next(it.get()));
        if (item.get() == nullptr) {
            return PyErr_Occurred() == nullptr;
        }
        auto size = PySequence_Size(item.get());
        if (size != 2) {
            if (size >= 0 || PyErr_ExceptionMatches(PyExc_TypeError) != 0) {
                PyErr_Clear();
                PyErr_SetString(PyExc_TypeError, "note must be a pair (text, location)");
            }
            return false;
        }
        // NOTE: the guards kept by the message keep the text and location alive
        auto text = steal(PySequence_GetItem(item.get(), 0));
        auto loc = steal(text.get() != nullptr ? PySequence_GetItem(item.get(), 1) : nullptr);
        auto note = clingo_note_t{};
        if (loc.get() == nullptr || !parse_text(text.get(), &note.text, &note.size) ||
            !parse_location(self, loc.get(), &note.location)) {
            return false;
        }
        msg->notes.push_back(note);
        msg->keep.emplace_back(std::move(text));
        msg->keep.emplace_back(std::move(loc));
    }
}

auto parse_message(PyObject *self, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames, char const *fname,
                   PyMessage *msg) -> bool {
    PyObject *code = unset_arg();
    PyObject *text = unset_arg();
    PyObject *loc = nullptr;
    PyObject *notes = nullptr;
    auto &m = msg->message;
    if (!parse_args(fname, {"code", "text"}, {"location", "notes"}, args, nargs, kwnames,
                    {&code, &text, &loc, &notes}) ||
        !parse_message_code(self, code, &m.code) || !parse_location(self, loc, &m.location) ||
        !parse_text(text, &m.text, &m.size) || !parse_notes(self, notes, msg)) {
        return false;
    }
    m.notes = msg->notes.data();
    m.notes_size = msg->notes.size();
    return true;
}

auto py_logger_tp_new(PyTypeObject *type, PyObject *args, PyObject *kwargs) -> PyObject * {
    static constexpr auto kwlist = std::array<char const *, 3>{"output", "limit", nullptr};
    PyObject *output = Py_None;
    PyObject *limit_obj = nullptr;
    if (PyArg_ParseTupleAndKeywords(args, kwargs, "|OO:Logger", cast_kw(kwlist), &output, &limit_obj) == 0) {
        return nullptr;
    }
    auto limit = default_message_limit;
    if (!parse_num(limit_obj, &limit, "limit")) {
        return nullptr;
    }
    if (output != Py_None && PyCallable_Check(output) == 0) {
        PyErr_SetString(PyExc_TypeError, "output must be callable or None");
        return nullptr;
    }
    auto *state = get_state_from_type(type);
    if (state == nullptr) {
        return nullptr;
    }
    auto *data = output != Py_None ? new (std::nothrow) LoggerOutput{} : nullptr;
    if (output != Py_None && data == nullptr) {
        return PyErr_NoMemory();
    }
    // NOTE: the clingo logger takes over the output data (also on failure)
    clingo_logger_t *logger = nullptr;
    if (!clingo_logger_new(data != nullptr ? logger_output : nullptr, data != nullptr ? logger_output_free : nullptr,
                           data, limit, &logger)) {
        return py_handle_error();
    }
    auto *obj = logger_new(reinterpret_cast<PyObject *>(type), logger);
    if (obj == nullptr || data == nullptr) {
        return obj;
    }
    auto *l = logger_cast(obj);
    l->output = Py_NewRef(output);
    l->types = Py_NewRef(state->logger_types);
    l->data = data;
    data->output = l->output;
    data->types = l->types;
    return obj;
}

auto py_logger_traverse(PyObject *self, visitproc visit, void *arg) -> int {
    auto *l = logger_cast(self);
    Py_VISIT(Py_TYPE(self));
    Py_VISIT(l->output);
    Py_VISIT(l->types);
    return 0;
}

auto py_logger_clear(PyObject *self) -> int {
    auto *l = logger_cast(self);
    logger_detach(self);
    Py_CLEAR(l->output);
    Py_CLEAR(l->types);
    return 0;
}

void py_logger_dealloc(PyObject *self) {
    PyObject_GC_UnTrack(self);
    py_logger_clear(self);
    clingo_logger_release(std::exchange(logger_cast(self)->logger, nullptr));
    auto *type = Py_TYPE(self);
    reinterpret_cast<freefunc>(PyType_GetSlot(type, Py_tp_free))(self);
    Py_DECREF(type);
}

auto py_logger_check(PyObject *self, PyObject *code_obj) -> PyObject * {
    auto code = clingo_message_code_t{0};
    if (!parse_message_code(self, code_obj, &code)) {
        return nullptr;
    }
    return PyBool_FromLong(clingo_logger_check(logger_cast(self)->logger, code) ? 1 : 0);
}

auto py_logger_print(PyObject *self, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames) -> PyObject * {
    auto msg = PyMessage{};
    if (!parse_message(self, args, nargs, kwnames, "print", &msg)) {
        return nullptr;
    }
    clingo_logger_print(logger_cast(self)->logger, &msg.message);
    Py_RETURN_NONE;
}

auto py_logger_log(PyObject *self, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames) -> PyObject * {
    auto msg = PyMessage{};
    if (!parse_message(self, args, nargs, kwnames, "log", &msg)) {
        return nullptr;
    }
    clingo_logger_log(logger_cast(self)->logger, &msg.message);
    Py_RETURN_NONE;
}

auto py_logger_enable(PyObject *self, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames) -> PyObject * {
    PyObject *code_obj = unset_arg();
    PyObject *enable_obj = nullptr;
    if (!parse_args("enable", {"code"}, {"enable"}, args, nargs, kwnames, {&code_obj, &enable_obj})) {
        return nullptr;
    }
    auto code = clingo_message_code_t{0};
    if (!parse_message_code(self, code_obj, &code)) {
        return nullptr;
    }
    auto enable = enable_obj != nullptr ? PyObject_IsTrue(enable_obj) : 1;
    if (enable < 0) {
        return nullptr;
    }
    clingo_logger_enable(logger_cast(self)->logger, code, enable != 0);
    Py_RETURN_NONE;
}

auto py_logger_enabled(PyObject *self, PyObject *code_obj) -> PyObject * {
    auto code = clingo_message_code_t{0};
    if (!parse_message_code(self, code_obj, &code)) {
        return nullptr;
    }
    return PyBool_FromLong(clingo_logger_enabled(logger_cast(self)->logger, code) ? 1 : 0);
}

auto py_logger_get_limit(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    return PyLong_FromSize_t(clingo_logger_get_limit(logger_cast(self)->logger));
}

auto py_logger_set_limit(PyObject *self, PyObject *value, [[maybe_unused]] void *closure) -> int {
    if (value == nullptr) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete limit");
        return -1;
    }
    auto limit = size_t{0};
    if (!parse_num(value, &limit, "limit")) {
        return -1;
    }
    clingo_logger_set_limit(logger_cast(self)->logger, limit);
    return 0;
}

auto py_logger_get_level(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *state = state_of(self);
    if (state == nullptr) {
        return nullptr;
    }
    return PyObject_CallFunction(state->message_code_enum, "i",
                                 static_cast<int>(clingo_logger_get_level(logger_cast(self)->logger)));
}

auto py_logger_set_level(PyObject *self, PyObject *value, [[maybe_unused]] void *closure) -> int {
    if (value == nullptr) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete level");
        return -1;
    }
    auto code = clingo_message_code_t{0};
    if (!parse_message_code(self, value, &code)) {
        return -1;
    }
    clingo_logger_set_level(logger_cast(self)->logger, code);
    return 0;
}

auto py_logger_methods = std::array{
    PyMethodDef{
        "check",
        py_logger_check,
        METH_O,
        PyDoc_STR("Decide whether a message with the given type is reported."),
    },
    PyMethodDef{
        "print",
        method_cast(py_logger_print),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Output a message unconditionally."),
    },
    PyMethodDef{
        "log",
        method_cast(py_logger_log),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Report a message if check accepts it."),
    },
    PyMethodDef{
        "enable",
        method_cast(py_logger_enable),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Enable or disable messages with the given type."),
    },
    PyMethodDef{
        "enabled",
        py_logger_enabled,
        METH_O,
        PyDoc_STR("Check whether messages with the given type might be reported."),
    },
    PyMethodDef{nullptr, nullptr, 0, nullptr},
};

auto py_logger_getset = std::array{
    PyGetSetDef{
        "limit",
        py_logger_get_limit,
        py_logger_set_limit,
        PyDoc_STR("The message limit (0 for no limit); setting it resets the count."),
        nullptr,
    },
    PyGetSetDef{
        "level",
        py_logger_get_level,
        py_logger_set_level,
        PyDoc_STR("The log level; messages with types below it are dropped."),
        nullptr,
    },
    PyGetSetDef{nullptr, nullptr, nullptr, nullptr, nullptr},
};

auto py_logger_slots = std::array{
    PyType_Slot{Py_tp_doc, const_cast<char *>("A logger deciding which messages are reported.")}, // NOLINT
    PyType_Slot{Py_tp_new, reinterpret_cast<void *>(py_logger_tp_new)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(py_logger_dealloc)},
    PyType_Slot{Py_tp_traverse, reinterpret_cast<void *>(py_logger_traverse)},
    PyType_Slot{Py_tp_clear, reinterpret_cast<void *>(py_logger_clear)},
    PyType_Slot{Py_tp_methods, py_logger_methods.data()},
    PyType_Slot{Py_tp_getset, py_logger_getset.data()},
    PyType_Slot{0, nullptr},
};

auto py_logger_spec = PyType_Spec{
    "clingo.core.Logger", sizeof(PyLoggerObject), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC, py_logger_slots.data(),
};

// library ownership

auto library_owner(CoreModuleState *state, clingo_lib_t *lib) -> PyObject * {
    return static_cast<PyObject *>(clingo_lib_get_owner(lib, &state->owner_tag));
}

//! Detach a library object from its clingo library.
//!
//! Removes the owner registration and releases the clingo library if the
//! object owns it.
void library_invalidate(PyObject *self) noexcept {
    auto *l = library_cast(self);
    auto *lib = std::exchange(l->lib, nullptr);
    if (lib == nullptr) {
        return;
    }
    if (clingo_lib_get_owner(lib, l->tag) == self) {
        // NOTE: removing an owner does not allocate and cannot fail
        std::ignore = clingo_lib_set_owner(lib, l->tag, nullptr);
    }
    if (l->owns) {
        clingo_lib_release(lib);
    }
}

//! Create a library object and register it as the owner of the clingo library.
//!
//! If owns is true, the reference to the clingo library is taken over (also
//! on failure).
auto library_new(CoreModuleState *state, clingo_lib_t *lib, bool owns) -> PyObject * {
    auto obj = steal(alloc_object(state->library_type));
    if (obj.get() == nullptr) {
        if (owns) {
            clingo_lib_release(lib);
        }
        return nullptr;
    }
    auto *l = library_cast(obj.get());
    l->lib = lib;
    l->tag = &state->owner_tag;
    l->owns = owns;
    l->keep = PyList_New(0);
    if (l->keep == nullptr) {
        return nullptr;
    }
    if (!clingo_lib_set_owner(lib, &state->owner_tag, obj.get())) {
        return py_handle_error();
    }
    return obj.release();
}

//! Invalidate a non-owning library object and release the reference held by its clingo library.
void library_finalizer(void *data) {
    // NOTE: objects cannot be released anymore once the interpreter is gone
    if (Py_IsInitialized() == 0) {
        return;
    }
    auto gil = GILGuard{};
    auto *obj = static_cast<PyObject *>(data);
    library_invalidate(obj);
    Py_DECREF(obj);
}

auto library_get(PyObject *self) -> clingo_lib_t * {
    auto *lib = library_cast(self)->lib;
    if (lib == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "library is no longer valid");
    }
    return lib;
}

// Library

auto py_library_tp_new(PyTypeObject *type, PyObject *args, PyObject *kwargs) -> PyObject * {
    static constexpr auto kwlist = std::array<char const *, 4>{
        "shared",
        "slotted",
        "fast_release",
        nullptr,
    };
    int shared = 1;
    int slotted = 1;
    int fast_release = 0;
    if (PyArg_ParseTupleAndKeywords(args, kwargs, "|ppp:Library", cast_kw(kwlist), &shared, &slotted, &fast_release) ==
        0) {
        return nullptr;
    }
    auto *state = get_state_from_type(type);
    if (state == nullptr) {
        return nullptr;
    }
    auto flags = clingo_lib_flags_t{0};
    if (shared != 0) {
        flags |= clingo_lib_flags_shared;
    }
    if (slotted != 0) {
        flags |= clingo_lib_flags_slotted;
    }
    if (fast_release != 0) {
        flags |= clingo_lib_flags_fast_release;
    }
    clingo_lib_t *lib = nullptr;
    if (!clingo_lib_new(flags, &lib)) {
        return py_handle_error();
    }
    return library_new(state, lib, true);
}

auto py_library_traverse(PyObject *self, visitproc visit, void *arg) -> int {
    auto *l = library_cast(self);
    Py_VISIT(Py_TYPE(self));
    Py_VISIT(l->keep);
    return 0;
}

auto py_library_clear(PyObject *self) -> int {
    Py_CLEAR(library_cast(self)->keep);
    return 0;
}

void py_library_dealloc(PyObject *self) {
    // NOTE: the clingo library is released after the kept objects (see core.hh)
    PyObject_GC_UnTrack(self);
    py_library_clear(self);
    library_invalidate(self);
    auto *type = Py_TYPE(self);
    reinterpret_cast<freefunc>(PyType_GetSlot(type, Py_tp_free))(self);
    Py_DECREF(type);
}

auto py_library_capsule(PyObject *self, [[maybe_unused]] PyObject *args) -> PyObject * {
    auto *lib = library_get(self);
    if (lib == nullptr) {
        return nullptr;
    }
    return PyCapsule_New(lib, "clingo_lib_t", nullptr);
}

auto py_library_configure_collection(PyObject *self, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames)
    -> PyObject * {
    PyObject *factor_obj = unset_arg();
    PyObject *minimum_obj = nullptr;
    if (!parse_args("configure_collection", {"factor"}, {"minimum"}, args, nargs, kwnames,
                    {&factor_obj, &minimum_obj})) {
        return nullptr;
    }
    auto factor = PyFloat_AsDouble(factor_obj);
    if (factor == -1 && PyErr_Occurred() != nullptr) {
        return nullptr;
    }
    auto minimum = default_gc_minimum;
    if (!parse_num(minimum_obj, &minimum, "minimum")) {
        return nullptr;
    }
    if (!(factor >= 0) || std::isinf(factor)) {
        PyErr_SetString(PyExc_ValueError, "factor must be finite and non-negative");
        return nullptr;
    }
    auto *lib = library_get(self);
    if (lib == nullptr) {
        return nullptr;
    }
    if (!clingo_lib_configure_collection(lib, factor, minimum)) {
        return py_handle_error();
    }
    Py_RETURN_NONE;
}

auto py_library_collect_symbols(PyObject *self, [[maybe_unused]] PyObject *args) -> PyObject * {
    auto *lib = library_get(self);
    if (lib == nullptr) {
        return nullptr;
    }
    auto collected = false;
    if (!clingo_lib_collect_symbols(lib, &collected)) {
        return py_handle_error();
    }
    return PyBool_FromLong(collected ? 1 : 0);
}

auto py_library_methods = std::array{
    PyMethodDef{
        "_capsule",
        py_library_capsule,
        METH_NOARGS,
        PyDoc_STR("Get a capsule holding the underlying C library object."),
    },
    PyMethodDef{
        "collect_symbols",
        py_library_collect_symbols,
        METH_NOARGS,
        PyDoc_STR("Schedule a garbage collection of the library's symbols."),
    },
    PyMethodDef{
        "configure_collection",
        method_cast(py_library_configure_collection),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Configure automatic garbage collection of the library's symbols."),
    },
    PyMethodDef{nullptr, nullptr, 0, nullptr},
};

auto py_library_slots = std::array{
    PyType_Slot{Py_tp_doc, const_cast<char *>("A library object managing clingo's core resources.")}, // NOLINT
    PyType_Slot{Py_tp_new, reinterpret_cast<void *>(py_library_tp_new)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(py_library_dealloc)},
    PyType_Slot{Py_tp_traverse, reinterpret_cast<void *>(py_library_traverse)},
    PyType_Slot{Py_tp_clear, reinterpret_cast<void *>(py_library_clear)},
    PyType_Slot{Py_tp_methods, py_library_methods.data()},
    PyType_Slot{0, nullptr},
};

auto py_library_spec = PyType_Spec{
    "clingo.core.Library", sizeof(PyLibraryObject), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC, py_library_slots.data(),
};

// Position

//! Create a position object taking over the given position (also on failure).
auto position_new(PyObject *type, uint64_t serial, clingo_position_t const *pos) -> PyObject * {
    auto *obj = alloc_object(type);
    if (obj == nullptr) {
        clingo_position_free(pos);
        return nullptr;
    }
    position_cast(obj)->pos = pos;
    position_cast(obj)->serial = serial;
    return obj;
}

auto py_position_tp_new(PyTypeObject *type, PyObject *args, PyObject *kwargs) -> PyObject * {
    static constexpr auto kwlist = std::array<char const *, 5>{"lib", "file", "line", "column", nullptr};
    PyObject *lib_obj = nullptr;
    PyObject *file_obj = nullptr;
    PyObject *line_obj = nullptr;
    PyObject *column_obj = nullptr;
    if (PyArg_ParseTupleAndKeywords(args, kwargs, "OUOO:Position", cast_kw(kwlist), &lib_obj, &file_obj, &line_obj,
                                    &column_obj) == 0) {
        return nullptr;
    }
    auto *state = get_state_from_type(type);
    if (state == nullptr) {
        return nullptr;
    }
    size_t line = 0;
    size_t column = 0;
    if (!parse_num(line_obj, &line, "line") || !parse_num(column_obj, &column, "column")) {
        return nullptr;
    }
    Py_ssize_t size = 0;
    auto const *file = PyUnicode_AsUTF8AndSize(file_obj, &size);
    if (file == nullptr) {
        return nullptr;
    }
    auto *lib = py_library_get(state->library_type, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }
    clingo_position_t const *pos = nullptr;
    if (!clingo_position_new(lib, file, static_cast<size_t>(size), line, column, &pos)) {
        return py_handle_error();
    }
    return position_new(reinterpret_cast<PyObject *>(type), clingo_lib_get_serial(lib), pos);
}

void py_position_dealloc(PyObject *self) {
    if (auto const *pos = position_cast(self)->pos; pos != nullptr) {
        clingo_position_free(pos);
    }
    free_object(self);
}

auto py_position_file(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    clingo_string_t file;
    clingo_position_file(position_cast(self)->pos, &file);
    return PyUnicode_FromStringAndSize(file.data, static_cast<Py_ssize_t>(file.size));
}

auto py_position_line(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    return PyLong_FromSize_t(clingo_position_line(position_cast(self)->pos));
}

auto py_position_column(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    return PyLong_FromSize_t(clingo_position_column(position_cast(self)->pos));
}

auto py_position_str(PyObject *self) -> PyObject * {
    return to_str(position_cast(self)->pos, clingo_position_to_string);
}

auto py_position_repr(PyObject *self) -> PyObject * {
    auto file = steal(py_position_file(self, nullptr));
    if (file.get() == nullptr) {
        return nullptr;
    }
    auto const *pos = position_cast(self)->pos;
    return PyUnicode_FromFormat("Position(%R,%zu,%zu)", file.get(), clingo_position_line(pos),
                                clingo_position_column(pos));
}

auto py_position_hash(PyObject *self) -> Py_hash_t {
    return py_hash(clingo_position_hash(position_cast(self)->pos));
}

auto py_position_richcompare(PyObject *a, PyObject *b, int op) -> PyObject * {
    if (PyObject_TypeCheck(b, Py_TYPE(a)) == 0) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    auto const *pa = position_cast(a)->pos;
    auto const *pb = position_cast(b)->pos;
    if (op == Py_EQ || op == Py_NE) {
        return PyBool_FromLong(clingo_position_equal(pa, pb) == (op == Py_EQ) ? 1 : 0);
    }
    Py_RETURN_RICHCOMPARE(clingo_position_compare(pa, pb), 0, op);
}

auto py_position_getset = std::array{
    PyGetSetDef{"file", py_position_file, nullptr, PyDoc_STR("The file name."), nullptr},
    PyGetSetDef{"line", py_position_line, nullptr, PyDoc_STR("The line number."), nullptr},
    PyGetSetDef{"column", py_position_column, nullptr, PyDoc_STR("The column number."), nullptr},
    PyGetSetDef{nullptr, nullptr, nullptr, nullptr, nullptr},
};

auto py_position_slots = std::array{
    PyType_Slot{Py_tp_doc, const_cast<char *>("A position in a source file.")}, // NOLINT
    PyType_Slot{Py_tp_new, reinterpret_cast<void *>(py_position_tp_new)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(py_position_dealloc)},
    PyType_Slot{Py_tp_str, reinterpret_cast<void *>(py_position_str)},
    PyType_Slot{Py_tp_repr, reinterpret_cast<void *>(py_position_repr)},
    PyType_Slot{Py_tp_hash, reinterpret_cast<void *>(py_position_hash)},
    PyType_Slot{Py_tp_richcompare, reinterpret_cast<void *>(py_position_richcompare)},
    PyType_Slot{Py_tp_getset, py_position_getset.data()},
    PyType_Slot{0, nullptr},
};

auto py_position_spec = PyType_Spec{
    "clingo.core.Position", sizeof(PyPositionObject), 0, Py_TPFLAGS_DEFAULT, py_position_slots.data(),
};

// Location

//! Create a location object taking over the given location (also on failure).
auto location_new(PyObject *type, uint64_t serial, clingo_location_t const *loc) -> PyObject * {
    auto *obj = alloc_object(type);
    if (obj == nullptr) {
        clingo_location_free(loc);
        return nullptr;
    }
    location_cast(obj)->loc = loc;
    location_cast(obj)->serial = serial;
    return obj;
}

auto py_location_tp_new(PyTypeObject *type, PyObject *args, PyObject *kwargs) -> PyObject * {
    static constexpr auto kwlist = std::array<char const *, 3>{"begin", "end", nullptr};
    PyObject *begin = nullptr;
    PyObject *end = nullptr;
    if (PyArg_ParseTupleAndKeywords(args, kwargs, "OO:Location", cast_kw(kwlist), &begin, &end) == 0) {
        return nullptr;
    }
    auto *state = get_state_from_type(type);
    if (state == nullptr) {
        return nullptr;
    }
    static constexpr char const *msg = "expected clingo.core.Position";
    if (!check_type(state->position_type, begin, msg) || !check_type(state->position_type, end, msg)) {
        return nullptr;
    }
    auto serial = position_cast(begin)->serial;
    if (!py_library_check(serial, position_cast(end)->serial, "position")) {
        return nullptr;
    }
    if (serial == 0) {
        serial = position_cast(end)->serial;
    }
    clingo_location_t const *loc = nullptr;
    if (!clingo_location_new(position_cast(begin)->pos, position_cast(end)->pos, &loc)) {
        return py_handle_error();
    }
    return location_new(reinterpret_cast<PyObject *>(type), serial, loc);
}

void py_location_dealloc(PyObject *self) {
    if (auto const *loc = location_cast(self)->loc; loc != nullptr) {
        clingo_location_free(loc);
    }
    free_object(self);
}

//! Create a position object holding a copy of the given position.
auto position_copy(PyObject *self, clingo_position_t const *pos) -> PyObject * {
    auto *state = state_of(self);
    if (state == nullptr) {
        return nullptr;
    }
    clingo_position_t const *res = nullptr;
    if (!clingo_position_copy(pos, &res)) {
        return py_handle_error();
    }
    return position_new(state->position_type, location_cast(self)->serial, res);
}

auto py_location_begin(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    return position_copy(self, clingo_location_begin(location_cast(self)->loc));
}

auto py_location_end(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    return position_copy(self, clingo_location_end(location_cast(self)->loc));
}

auto py_location_str(PyObject *self) -> PyObject * {
    return to_str(location_cast(self)->loc, clingo_location_to_string);
}

auto py_location_repr(PyObject *self) -> PyObject * {
    auto begin = steal(py_location_begin(self, nullptr));
    auto end = steal(begin.get() != nullptr ? py_location_end(self, nullptr) : nullptr);
    if (end.get() == nullptr) {
        return nullptr;
    }
    return PyUnicode_FromFormat("Location(%R,%R)", begin.get(), end.get());
}

auto py_location_hash(PyObject *self) -> Py_hash_t {
    return py_hash(clingo_location_hash(location_cast(self)->loc));
}

auto py_location_richcompare(PyObject *a, PyObject *b, int op) -> PyObject * {
    if (PyObject_TypeCheck(b, Py_TYPE(a)) == 0) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    auto const *la = location_cast(a)->loc;
    auto const *lb = location_cast(b)->loc;
    if (op == Py_EQ || op == Py_NE) {
        return PyBool_FromLong(clingo_location_equal(la, lb) == (op == Py_EQ) ? 1 : 0);
    }
    Py_RETURN_RICHCOMPARE(clingo_location_compare(la, lb), 0, op);
}

auto py_location_getset = std::array{
    PyGetSetDef{"begin", py_location_begin, nullptr, PyDoc_STR("The beginning of the location."), nullptr},
    PyGetSetDef{"end", py_location_end, nullptr, PyDoc_STR("The end of the location."), nullptr},
    PyGetSetDef{nullptr, nullptr, nullptr, nullptr, nullptr},
};

auto py_location_slots = std::array{
    PyType_Slot{Py_tp_doc, const_cast<char *>("A range of positions in a source file.")}, // NOLINT
    PyType_Slot{Py_tp_new, reinterpret_cast<void *>(py_location_tp_new)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(py_location_dealloc)},
    PyType_Slot{Py_tp_str, reinterpret_cast<void *>(py_location_str)},
    PyType_Slot{Py_tp_repr, reinterpret_cast<void *>(py_location_repr)},
    PyType_Slot{Py_tp_hash, reinterpret_cast<void *>(py_location_hash)},
    PyType_Slot{Py_tp_richcompare, reinterpret_cast<void *>(py_location_richcompare)},
    PyType_Slot{Py_tp_getset, py_location_getset.data()},
    PyType_Slot{0, nullptr},
};

auto py_location_spec = PyType_Spec{
    "clingo.core.Location", sizeof(PyLocationObject), 0, Py_TPFLAGS_DEFAULT, py_location_slots.data(),
};

// module

auto py_version([[maybe_unused]] PyObject *self, [[maybe_unused]] PyObject *args) -> PyObject * {
    int major = 0;
    int minor = 0;
    int patch = 0;
    clingo_version(&major, &minor, &patch);
    return Py_BuildValue("(iii)", major, minor, patch);
}

auto core_methods = std::array{
    PyMethodDef{
        "version",
        py_version,
        METH_NOARGS,
        PyDoc_STR("Get clingo's version as a (major, minor, revision) tuple."),
    },
    PyMethodDef{nullptr, nullptr, 0, nullptr},
};

constexpr auto message_code_members = std::array<IntEnumMember, 9>{
    IntEnumMember{"Trace", static_cast<int>(clingo_message_code_trace)},
    IntEnumMember{"Debug", static_cast<int>(clingo_message_code_debug)},
    IntEnumMember{"Info", static_cast<int>(clingo_message_code_info)},
    IntEnumMember{"OperationUndefined", static_cast<int>(clingo_message_code_operation_undefined)},
    IntEnumMember{"AtomUndefined", static_cast<int>(clingo_message_code_atom_undefined)},
    IntEnumMember{"FileIncluded", static_cast<int>(clingo_message_code_file_included)},
    IntEnumMember{"GlobalVariable", static_cast<int>(clingo_message_code_global_variable)},
    IntEnumMember{"Warn", static_cast<int>(clingo_message_code_warn)},
    IntEnumMember{"Error", static_cast<int>(clingo_message_code_error)},
};

auto core_module_traverse(PyObject *module, visitproc visit, void *arg) -> int {
    auto *state = static_cast<CoreModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        return 0;
    }
    for (auto member : state_members) {
        Py_VISIT(state->*member);
    }
    return 0;
}

auto core_module_clear(PyObject *module) -> int {
    auto *state = static_cast<CoreModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        return 0;
    }
    for (auto member : state_members) {
        Py_CLEAR(state->*member);
    }
    return 0;
}

void core_module_free(void *module) {
    core_module_clear(static_cast<PyObject *>(module));
}

PyModuleDef core_def = {
    PyModuleDef_HEAD_INIT,
    "clingo.core",
    PyDoc_STR("Core functionality used throughout the clingo package."),
    static_cast<Py_ssize_t>(sizeof(CoreModuleState)),
    core_methods.data(),
    nullptr,
    core_module_traverse,
    core_module_clear,
    core_module_free,
};

} // namespace

auto py_library_type() -> PyObject * {
    return get_type(&CoreModuleState::library_type);
}

auto py_logger_get(PyObject *type, PyObject *logger, clingo_logger_t **out) -> bool {
    *out = nullptr;
    if (logger == Py_None) {
        return true;
    }
    auto *state = get_state_from_type(reinterpret_cast<PyTypeObject *>(type));
    if (state == nullptr || !check_type(state->logger_type, logger, "logger must be a clingo.core.Logger or None")) {
        return false;
    }
    *out = logger_cast(logger)->logger;
    return true;
}

auto py_logger_wrap(PyObject *type, clingo_logger_t *logger) -> PyObject * {
    auto *state = get_state_from_type(reinterpret_cast<PyTypeObject *>(type));
    if (state == nullptr) {
        return nullptr;
    }
    clingo_logger_acquire(logger);
    return logger_new(state->logger_type, logger);
}

auto py_library_serial(PyObject *library) -> uint64_t {
    auto const *lib = library != nullptr ? library_cast(library)->lib : nullptr;
    return lib != nullptr ? clingo_lib_get_serial(lib) : 0;
}

auto py_library_check(uint64_t expected, uint64_t actual, char const *what) -> bool {
    if (expected != 0 && actual != 0 && expected != actual) {
        PyErr_Format(PyExc_ValueError,
                     "%s was created with a different library (objects of different libraries must not be mixed, "
                     "see clingo.symbol.import_symbol and clingo.ast.import_ast)",
                     what);
        return false;
    }
    return true;
}

auto py_library_get(PyObject *type, PyObject *obj) -> clingo_lib_t * {
    if (!check_type(type, obj, "expected clingo.core.Library")) {
        return nullptr;
    }
    return library_get(obj);
}

auto py_library_attach(PyObject *type, clingo_lib_t *lib) -> PyObject * {
    auto *state = get_state_from_type(reinterpret_cast<PyTypeObject *>(type));
    if (state == nullptr) {
        return nullptr;
    }
    if (auto *owner = library_owner(state, lib); owner != nullptr) {
        return Py_NewRef(owner);
    }
    auto obj = steal(library_new(state, lib, false));
    if (obj.get() == nullptr) {
        return nullptr;
    }
    // the clingo library keeps the non-owning object alive; if this fails,
    // destroying the object removes its registration
    if (!clingo_lib_add_finalizer(lib, library_finalizer, obj.get())) {
        return py_handle_error();
    }
    Py_INCREF(obj.get());
    return obj.release();
}

auto py_library_keep(PyObject *type, PyObject *library, PyObject *obj) -> bool {
    if (!check_type(type, library, "expected clingo.core.Library")) {
        return false;
    }
    auto *keep = library_cast(library)->keep;
    if (keep == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "library is no longer valid");
        return false;
    }
    return PyList_Append(keep, obj) == 0;
}

auto py_location_type() -> PyObject * {
    return get_type(&CoreModuleState::location_type);
}

auto py_location_new(PyObject *type, uint64_t serial, clingo_location_t const *loc) -> PyObject * {
    clingo_location_t const *res = nullptr;
    if (!clingo_location_copy(loc, &res)) {
        return py_handle_error();
    }
    return location_new(type, serial, res);
}

auto py_location_get(PyObject *type, uint64_t serial, PyObject *obj) -> clingo_location_t const * {
    if (!check_type(type, obj, "expected clingo.core.Location") ||
        !py_library_check(serial, location_cast(obj)->serial, "location")) {
        return nullptr;
    }
    return location_cast(obj)->loc;
}

//! Create a named tuple type and add it to the given module.
//!
//! @param mod the module
//! @param name the name of the type
//! @param fields the space-separated field names
//! @param defaults the defaults of the last fields (a new reference, may be nullptr on error)
//! @param out the resulting type (a new reference)
auto add_named_tuple(PyObject *mod, char const *name, char const *fields, PyObject *defaults, PyObject **out) -> bool {
    auto py_defaults = steal(defaults);
    auto collections = steal(py_defaults.get() != nullptr ? PyImport_ImportModule("collections") : nullptr);
    auto namedtuple =
        steal(collections.get() != nullptr ? PyObject_GetAttrString(collections.get(), "namedtuple") : nullptr);
    auto mod_name = steal(namedtuple.get() != nullptr ? PyObject_GetAttrString(mod, "__name__") : nullptr);
    auto args = steal(mod_name.get() != nullptr ? Py_BuildValue("(ss)", name, fields) : nullptr);
    auto kwargs =
        steal(args.get() != nullptr ? Py_BuildValue("{sOsO}", "defaults", py_defaults.get(), "module", mod_name.get())
                                    : nullptr);
    *out = kwargs.get() != nullptr ? PyObject_Call(namedtuple.get(), args.get(), kwargs.get()) : nullptr;
    return *out != nullptr && PyModule_AddObjectRef(mod, name, *out) == 0;
}

auto create_core(PyObject *parent) -> PyObject * {
    auto core_mod = PyGuard{nullptr};
    if (!add_submodule(parent, &core_def, &core_mod.get())) {
        return nullptr;
    }
    auto *state = get_state(core_mod.get());
    if (state == nullptr ||
        !add_int_enum(core_mod.get(), "MessageCode", message_code_members, &state->message_code_enum, {}) ||
        !add_type(core_mod.get(), "Logger", &py_logger_spec, &state->logger_type) ||
        !add_type(core_mod.get(), "Library", &py_library_spec, &state->library_type) ||
        !add_type(core_mod.get(), "Position", &py_position_spec, &state->position_type) ||
        !add_type(core_mod.get(), "Location", &py_location_spec, &state->location_type) ||
        !add_view_types(core_mod.get(), &state->keys_view_type, &state->values_view_type, &state->items_view_type) ||
        !add_named_tuple(core_mod.get(), "Note", "text location", Py_BuildValue("(O)", Py_None), &state->note_type) ||
        !add_named_tuple(core_mod.get(), "Message", "code text location notes", Py_BuildValue("(O())", Py_None),
                         &state->message_type)) {
        return nullptr;
    }
    state->logger_types = PyTuple_Pack(static_cast<Py_ssize_t>(LoggerTypes::size), state->message_code_enum,
                                       state->location_type, state->note_type, state->message_type);
    if (state->logger_types == nullptr) {
        return nullptr;
    }
    auto abc = steal(PyImport_ImportModule("collections.abc"));
    if (abc.get() == nullptr) {
        return nullptr;
    }
    state->set_abc = PyObject_GetAttrString(abc.get(), "Set");
    state->mapping_abc = state->set_abc != nullptr ? PyObject_GetAttrString(abc.get(), "Mapping") : nullptr;
    if (state->mapping_abc == nullptr) {
        return nullptr;
    }
    return core_mod.release();
}

auto py_keys_view_type() -> PyObject * {
    return get_type(&CoreModuleState::keys_view_type);
}

auto py_values_view_type() -> PyObject * {
    return get_type(&CoreModuleState::values_view_type);
}

auto py_items_view_type() -> PyObject * {
    return get_type(&CoreModuleState::items_view_type);
}

auto py_set_abc(PyTypeObject *type) -> PyObject * {
    auto *state = get_state_from_type(type);
    return state != nullptr ? state->set_abc : nullptr;
}

auto py_mapping_abc(PyTypeObject *type) -> PyObject * {
    auto *state = get_state_from_type(type);
    return state != nullptr ? state->mapping_abc : nullptr;
}

} // namespace PyClingo
