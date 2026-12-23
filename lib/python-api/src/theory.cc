#define PY_SSIZE_T_CLEAN

#include "theory.hh"
#include "app.hh"
#include "ast.hh"
#include "control.hh"
#include "solve.hh"
#include "stats.hh"
#include "symbol.hh"
#include "util.hh"

#include <array>
#include <cstring>

namespace PyClingo {

namespace {

using PyTheoryObject = struct {
    PyObject_HEAD
    clingo_theory_t theory;
    //! The serial number of the library the theory was created with (see py_library_check).
    uint64_t serial;
    bool initialized;
};

using PyTheoryAssignmentObject = struct {
    PyObject_HEAD
    PyObject *owner;
    uint32_t thread_id;
};

using PyTheoryAssignmentIterObject = struct {
    PyObject_HEAD
    PyObject *owner;
    size_t index;
    uint32_t thread_id;
    bool init;
    bool has_value;
};

struct TheoryModuleState {
    PyObject *lib_type{nullptr};
    PyObject *ast_type{nullptr};
    PyObject *symbol_type{nullptr};
    PyObject *stats_type{nullptr};
    PyObject *model_type{nullptr};
    PyObject *app_options_type{nullptr};
    PyObject *theory_type{nullptr};
    PyObject *assignment_type{nullptr};
    PyObject *assignment_iter_type{nullptr};
    PyObject *control_type{nullptr};
};

// NOTE: this is fine because the default constructed symbol does not need to be released.
using SymbolGuard = Guard<clingo_symbol_t, clingo_symbol_release>;

class ValueGuard {
  public:
    ValueGuard() = default;
    ~ValueGuard() {
        if (value_.type == clingo_theory_value_type_symbol) {
            clingo_symbol_release(value_.symbol);
        }
    }
    ValueGuard(ValueGuard const &) = delete;
    auto operator=(ValueGuard const &) -> ValueGuard & = delete;
    ValueGuard(ValueGuard &&other) noexcept : value_{std::exchange(other.value_, default_value_)} {}
    auto operator=(ValueGuard &&other) noexcept -> ValueGuard & {
        if (this != &other) {
            if (value_.type == clingo_theory_value_type_symbol) {
                clingo_symbol_release(value_.symbol);
            }
            value_ = std::exchange(other.value_, default_value_);
        }
        return *this;
    }
    auto get() -> clingo_theory_value_t & { return value_; }
    [[nodiscard]] auto get() const -> clingo_theory_value_t const & { return value_; }
    void destroy() {
        if (value_.type == clingo_theory_value_type_symbol) {
            clingo_symbol_release(value_.symbol);
        }
        value_ = default_value_;
    }

  private:
    static constexpr auto default_value_ = clingo_theory_value_t{clingo_theory_value_type_int, {0}};
    clingo_theory_value_t value_{default_value_};
};

auto get_state(PyObject *module) -> TheoryModuleState * {
    auto *state = static_cast<TheoryModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "theory module state is unavailable");
        return nullptr;
    }
    return state;
}

auto get_state_from_self(PyObject *self) -> TheoryModuleState * {
    auto *mod = PyType_GetModule(Py_TYPE(self));
    if (mod == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "failed to resolve theory module");
        return nullptr;
    }
    return get_state(mod);
}

//! Get the clingo control object of a `clingo.control.Control` argument.
auto control_arg(PyObject *self, uint64_t serial, PyObject *obj) -> clingo_control_t * {
    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    return py_control_get(state->control_type, serial, obj);
}

//! Get the clingo library of a `clingo.core.Library` argument.
auto library_arg(PyObject *self, PyObject *obj) -> clingo_lib_t * {
    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    return py_library_get(state->lib_type, obj);
}

//! Get the clingo logger of a `clingo.core.Logger` argument (nullptr for None).
//!
//! The clingo logger is borrowed from the argument.
auto logger_arg(PyObject *self, PyObject *obj, clingo_logger_t **log) -> bool {
    auto *state = get_state_from_self(self);
    return state != nullptr && py_logger_get(state->lib_type, obj, log);
}

auto py_theory_cast(PyObject *obj) -> PyTheoryObject * {
    return reinterpret_cast<PyTheoryObject *>(obj);
}

auto py_theory_check(PyObject *obj) -> PyTheoryObject * {
    auto *ret = py_theory_cast(obj);
    if (!ret->initialized) {
        PyErr_SetString(PyExc_RuntimeError, "theory is not initialized");
        return nullptr;
    }
    return ret;
}

auto py_theory_assignment_cast(PyObject *obj) -> PyTheoryAssignmentObject * {
    return reinterpret_cast<PyTheoryAssignmentObject *>(obj);
}

auto py_theory_assignment_iter_cast(PyObject *obj) -> PyTheoryAssignmentIterObject * {
    return reinterpret_cast<PyTheoryAssignmentIterObject *>(obj);
}

auto parse_symbol(TheoryModuleState *state, uint64_t serial, PyObject *obj, clingo_symbol_t *sym, char const *what)
    -> bool {
    if (state == nullptr) {
        return false;
    }
    auto res = py_symbol_check(state->symbol_type, serial, obj, sym);
    if (res < 0) {
        return false;
    }
    if (res == 0) {
        PyErr_Format(PyExc_TypeError, "%s must be a Symbol", what);
        return false;
    }
    return true;
}

auto py_value_to_object(TheoryModuleState *state, uint64_t serial, clingo_theory_value_t const &value) -> PyObject * {
    switch (static_cast<clingo_theory_value_type_e>(value.type)) {
        case clingo_theory_value_type_int: {
            return PyLong_FromLong(value.int_number);
        }
        case clingo_theory_value_type_double: {
            return PyFloat_FromDouble(value.double_number);
        }
        case clingo_theory_value_type_symbol: {
            return py_symbol_new(state->symbol_type, serial, value.symbol, true);
        }
    }
    PyErr_SetString(PyExc_RuntimeError, "invalid theory value type");
    return nullptr;
}

auto py_symbol_value_pair(TheoryModuleState *state, uint64_t serial, clingo_symbol_t symbol,
                          clingo_theory_value_t const &value) -> PyObject * {
    auto sym_obj = steal(py_symbol_new(state->symbol_type, serial, symbol, true));
    if (sym_obj.get() == nullptr) {
        return nullptr;
    }
    auto val_obj = steal(py_value_to_object(state, serial, value));
    if (val_obj.get() == nullptr) {
        return nullptr;
    }
    auto ret = steal(PyTuple_New(2));
    if (ret.get() == nullptr) {
        return nullptr;
    }
    PyTuple_SetItem(ret.get(), 0, sym_obj.release());
    PyTuple_SetItem(ret.get(), 1, val_obj.release());
    return ret.release();
}

// TheoryAssignmentIter

auto py_theory_assignment_iter_new(PyObject *type, PyObject *owner, uint32_t thread_id) -> PyObject * {
    auto *to = reinterpret_cast<PyTypeObject *>(type);
    auto *obj = PyType_GenericAlloc(to, 0);
    if (obj == nullptr) {
        return nullptr;
    }
    auto *a = py_theory_assignment_iter_cast(obj);
    a->owner = Py_NewRef(owner);
    a->thread_id = thread_id;
    a->init = true;
    a->has_value = true;
    a->index = 0;
    return obj;
}

auto py_theory_assignment_iter_traverse(PyObject *self, visitproc visit, void *arg) -> int {
    auto *a = py_theory_assignment_iter_cast(self);
    Py_VISIT(Py_TYPE(self));
    Py_VISIT(a->owner);
    return 0;
}

auto py_theory_assignment_iter_clear(PyObject *self) -> int {
    auto *a = py_theory_assignment_iter_cast(self);
    Py_CLEAR(a->owner);
    return 0;
}

auto py_theory_assignment_iter_next(PyObject *self) -> PyObject * {
    auto *a = py_theory_assignment_iter_cast(self);
    if (a->owner == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "assignment iterator is invalid");
        return nullptr;
    }
    auto *o = py_theory_check(a->owner);
    if (o == nullptr) {
        return nullptr;
    }
    if (o->theory.assignment_next == nullptr || o->theory.assignment_get_value == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "assignment not implemented");
        return nullptr;
    }

    if (a->has_value) {
        if (!o->theory.assignment_next(o->theory.self, a->thread_id, &a->init, &a->index, &a->has_value)) {
            return py_handle_error();
        }
        if (a->has_value) {
            auto symbol = Guard<clingo_symbol_t, clingo_symbol_release>{};
            auto value = ValueGuard{};
            if (!o->theory.assignment_get_value(o->theory.self, a->thread_id, a->index, &symbol.get(), &value.get(),
                                                &a->has_value)) {
                return py_handle_error();
            }
            if (!a->has_value) {
                PyErr_SetNone(PyExc_StopIteration);
                return nullptr;
            }
            auto *state = get_state_from_self(self);
            if (state == nullptr) {
                return nullptr;
            }
            return py_symbol_value_pair(state, o->serial, symbol.get(), value.get());
        }
    }

    PyErr_SetNone(PyExc_StopIteration);
    return nullptr;
}

auto py_theory_assignment_iter_slots = std::array{
    PyType_Slot{Py_tp_doc, PyDoc_STR(const_cast<char *>("Iterator over theory assignment values."))},
    PyType_Slot{Py_tp_iter, reinterpret_cast<void *>(PyObject_SelfIter)},
    PyType_Slot{Py_tp_iternext, reinterpret_cast<void *>(py_theory_assignment_iter_next)},
    PyType_Slot{Py_tp_traverse, reinterpret_cast<void *>(py_theory_assignment_iter_traverse)},
    PyType_Slot{Py_tp_clear, reinterpret_cast<void *>(py_theory_assignment_iter_clear)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(free_object)},
    PyType_Slot{0, nullptr},
};

auto py_theory_assignment_iter_spec = PyType_Spec{
    "clingo.theory._TheoryAssignmentIter",
    sizeof(PyTheoryAssignmentIterObject),
    0,
    Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC | Py_TPFLAGS_DISALLOW_INSTANTIATION,
    py_theory_assignment_iter_slots.data(),
};

// TheoryAssignment

auto py_theory_assignment_traverse(PyObject *self, visitproc visit, void *arg) -> int {
    auto *a = py_theory_assignment_cast(self);
    Py_VISIT(Py_TYPE(self));
    Py_VISIT(a->owner);
    return 0;
}

auto py_theory_assignment_clear(PyObject *self) -> int {
    auto *a = py_theory_assignment_cast(self);
    Py_CLEAR(a->owner);
    return 0;
}

auto py_theory_assignment_new(PyObject *type, PyObject *owner, uint32_t thread_id) -> PyObject * {
    auto *to = reinterpret_cast<PyTypeObject *>(type);
    auto *obj = PyType_GenericAlloc(to, 0);
    if (obj == nullptr) {
        return nullptr;
    }
    auto *a = py_theory_assignment_cast(obj);
    a->owner = Py_NewRef(owner);
    a->thread_id = thread_id;
    return obj;
}

auto py_theory_assignment_get(PyObject *self, PyObject *arg) -> PyObject * {
    auto *a = py_theory_assignment_cast(self);
    if (a->owner == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "assignment is invalid");
        return nullptr;
    }
    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    auto *o = py_theory_check(a->owner);
    if (o == nullptr) {
        return nullptr;
    }

    clingo_symbol_t sym = 0;
    if (!parse_symbol(state, o->serial, arg, &sym, "symbol")) {
        return nullptr;
    }

    if (o->theory.lookup_symbol == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "lookup_symbol not implemented");
        return nullptr;
    }

    size_t index = 0;
    bool found = false;
    if (!o->theory.lookup_symbol(o->theory.self, sym, &index, &found)) {
        return py_handle_error();
    }
    if (!found) {
        Py_RETURN_NONE;
    }
    return PyLong_FromSize_t(index);
}

auto py_theory_assignment_at(PyObject *self, PyObject *arg) -> PyObject * {
    auto *a = py_theory_assignment_cast(self);
    if (a->owner == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "assignment is invalid");
        return nullptr;
    }
    auto *o = py_theory_check(a->owner);
    if (o == nullptr) {
        return nullptr;
    }

    size_t index = 0;
    bool is_index = PyIndex_Check(arg) != 0;
    if (is_index) {
        if (!parse_num(arg, &index, "index")) {
            return nullptr;
        }
    } else {
        auto *state = get_state_from_self(self);
        if (state == nullptr) {
            return nullptr;
        }

        clingo_symbol_t symbol = 0;
        auto is_symbol = py_symbol_check(state->symbol_type, o->serial, arg, &symbol);
        if (is_symbol < 0) {
            return nullptr;
        }
        if (is_symbol == 0) {
            PyErr_SetString(PyExc_TypeError, "index must be an integer or Symbol");
            return nullptr;
        }

        if (o->theory.lookup_symbol == nullptr) {
            PyErr_SetString(PyExc_NotImplementedError, "lookup_symbol not implemented");
            return nullptr;
        }

        bool found = false;
        if (!o->theory.lookup_symbol(o->theory.self, symbol, &index, &found)) {
            return py_handle_error();
        }
        if (!found) {
            PyErr_SetString(PyExc_IndexError, "invalid symbol");
            return nullptr;
        }
    }

    if (o->theory.assignment_get_value == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "assignment_get_value not implemented");
        return nullptr;
    }

    SymbolGuard symbol{};
    ValueGuard value{};
    bool has_value = true;
    if (!o->theory.assignment_get_value(o->theory.self, a->thread_id, index, &symbol.get(), &value.get(), &has_value)) {
        return py_handle_error();
    }
    if (!has_value) {
        PyErr_SetString(PyExc_IndexError, "invalid index");
        return nullptr;
    }
    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    return py_value_to_object(state, o->serial, value.get());
}

auto py_theory_assignment_iter(PyObject *self) -> PyObject * {
    auto *a = py_theory_assignment_cast(self);
    if (a->owner == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "assignment is invalid");
        return nullptr;
    }

    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }

    return py_theory_assignment_iter_new(state->assignment_iter_type, a->owner, a->thread_id);
}

auto py_theory_init(PyObject *self, PyObject *args, PyObject *kwargs) -> int {
    PyObject *lib_obj = nullptr;
    PyObject *create_obj = nullptr;
    static constexpr auto kwlist = std::array<char const *, 3>{"", "", nullptr};
    if (PyArg_ParseTupleAndKeywords(args, kwargs, "OO|:Theory", cast_kw(kwlist), &lib_obj, &create_obj) == 0) {
        return -1;
    }

    auto *o = py_theory_cast(self);
    if (o->initialized) {
        PyErr_SetString(PyExc_RuntimeError, "theory is already initialized");
        return -1;
    }
    if (!PyCapsule_CheckExact(create_obj)) {
        PyErr_SetString(PyExc_TypeError, "create must be a capsule");
        return -1;
    }
    const auto *cap_name = PyCapsule_GetName(create_obj);
    if (cap_name == nullptr) {
        if (PyErr_Occurred() == nullptr) {
            PyErr_SetString(PyExc_ValueError, "theory initialization function expected");
        }
        return -1;
    }
    if (std::strcmp(cap_name, "clingo_theory_create") != 0) {
        PyErr_SetString(PyExc_ValueError, "theory initialization function expected");
        return -1;
    }
    auto *ptr = PyCapsule_GetPointer(create_obj, "clingo_theory_create");
    if (ptr == nullptr) {
        return -1;
    }

    auto create = reinterpret_cast<bool (*)(clingo_lib_t *, clingo_theory_t *)>(ptr);
    if (create == nullptr) {
        PyErr_SetString(PyExc_ValueError, "create function must not be null");
        return -1;
    }

    auto *lib = library_arg(self, lib_obj);
    if (lib == nullptr) {
        return -1;
    }
    o->serial = clingo_lib_get_serial(lib);
    if (!create(lib, &o->theory)) {
        py_handle_error();
        return -1;
    }
    o->initialized = true;
    return 0;
}

auto py_theory_traverse(PyObject *self, visitproc visit, void *arg) -> int {
    Py_VISIT(Py_TYPE(self));
    return 0;
}

void py_theory_dealloc(PyObject *self) {
    // NOTE: the theory is not destroyed in a clear function because control
    // objects in the same reference cycle might still use it
    PyObject_GC_UnTrack(self);
    auto *o = py_theory_cast(self);
    if (o->theory.destroy != nullptr && o->theory.self != nullptr) {
        o->theory.destroy(o->theory.self);
    }
    std::memset(&o->theory, 0, sizeof(o->theory));
    o->initialized = false;
    free_object(self);
}

auto py_theory_register(PyObject *self, PyObject *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    auto *ctl = control_arg(self, o->serial, arg);
    if (ctl == nullptr) {
        return nullptr;
    }
    // NOTE: theories register propagators referring to themselves
    if (!py_control_keep(arg, self)) {
        return nullptr;
    }
    if (o->theory.register_theory == nullptr) {
        Py_RETURN_NONE;
    }
    if (!o->theory.register_theory(o->theory.self, ctl)) {
        return py_handle_error();
    }

    Py_RETURN_NONE;
}

struct RewriteData {
    PyObject *ast_type;
    uint64_t serial;
    PyObject *callback;
};

auto rewrite_ast_cb(clingo_ast_t *ast, void *data) -> bool {
    auto *d = static_cast<RewriteData *>(data);
    clingo_ast_t *copy = nullptr;
    if (!clingo_ast_copy(ast, &copy)) {
        return false;
    }
    auto stm = steal(py_ast_new(d->ast_type, d->serial, copy));
    if (stm.get() == nullptr) {
        return store_python_error("converting AST to Python object failed");
    }
    auto ret = steal(PyObject_CallFunctionObjArgs(d->callback, stm.get(), nullptr));
    if (ret.get() == nullptr) {
        return store_python_error("rewrite callback failed");
    }
    return true;
}

auto py_theory_rewrite(PyObject *self, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *stm_obj = unset_arg();
    PyObject *callback = unset_arg();
    if (!parse_args("rewrite", {"statement", "callback"}, {}, args, nargs, {&stm_obj, &callback})) {
        return nullptr;
    }
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    if (PyCallable_Check(callback) == 0) {
        PyErr_SetString(PyExc_TypeError, "callback must be callable");
        return nullptr;
    }

    if (o->theory.rewrite_ast == nullptr) {
        auto ret = steal(PyObject_CallFunctionObjArgs(callback, stm_obj, nullptr));
        if (ret.get() == nullptr) {
            return nullptr;
        }
        Py_RETURN_NONE;
    }

    auto *state = get_state_from_self(self);
    auto *stm = state != nullptr ? py_ast_get(state->ast_type, o->serial, stm_obj) : nullptr;
    if (stm == nullptr) {
        return nullptr;
    }
    auto data = RewriteData{state->ast_type, o->serial, callback};
    if (!o->theory.rewrite_ast(o->theory.self, stm, rewrite_ast_cb, &data)) {
        return py_handle_error();
    }

    Py_RETURN_NONE;
}

struct ParseData {
    clingo_program_t *prg;
    clingo_theory_t const *theory;
};

auto parse_rewrite_cb(clingo_ast_t *ast, void *data) -> bool {
    auto *d = static_cast<ParseData *>(data);
    if (d->theory->rewrite_ast == nullptr) {
        return clingo_program_add(d->prg, ast);
    }
    return d->theory->rewrite_ast(
        d->theory->self, ast,
        [](clingo_ast_t *rewritten, void *dst) -> bool {
            return clingo_program_add(static_cast<clingo_program_t *>(dst), rewritten);
        },
        d->prg);
}

auto py_theory_rewrite_string(PyObject *self, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *ctl_obj = unset_arg();
    PyObject *prg_obj = unset_arg();
    PyObject *logger = Py_None;
    if (!parse_args("rewrite_string", {"lib", "control", "program"}, {"logger"}, args, nargs,
                    {&lib_obj, &ctl_obj, &prg_obj, &logger})) {
        return nullptr;
    }
    std::string_view text;
    if (!parse_str(prg_obj, &text, "program")) {
        return nullptr;
    }
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }

    auto *lib = library_arg(self, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }
    auto *ctl = control_arg(self, clingo_lib_get_serial(lib), ctl_obj);
    if (ctl == nullptr) {
        return nullptr;
    }

    clingo_logger_t *log = nullptr;
    if (!logger_arg(self, logger, &log)) {
        return nullptr;
    }
    clingo_program_t *prg = nullptr;
    if (!clingo_program_new(lib, log, &prg)) {
        return py_handle_error();
    }
    auto guard = Guard<clingo_program_t *, clingo_program_free>(prg);

    ParseData data{prg, &o->theory};
    if (!clingo_ast_parse_string(lib, text.data(), text.size(), ctl, log, parse_rewrite_cb, &data)) {
        return py_handle_error();
    }
    if (!clingo_control_join(ctl, prg)) {
        return py_handle_error();
    }

    Py_RETURN_NONE;
}

auto py_theory_rewrite_files(PyObject *self, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *ctl_obj = unset_arg();
    PyObject *files_obj = unset_arg();
    PyObject *logger = Py_None;
    if (!parse_args("rewrite_files", {"lib", "control", "files"}, {"logger"}, args, nargs,
                    {&lib_obj, &ctl_obj, &files_obj, &logger})) {
        return nullptr;
    }
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }

    PyGuard seq;
    PyBuffer<clingo_string_t> files;
    if (!parse_string_sequence(files_obj, seq, files, "files must be a sequence of strings")) {
        return nullptr;
    }

    auto *lib = library_arg(self, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }
    auto *ctl = control_arg(self, clingo_lib_get_serial(lib), ctl_obj);
    if (ctl == nullptr) {
        return nullptr;
    }

    clingo_logger_t *log = nullptr;
    if (!logger_arg(self, logger, &log)) {
        return nullptr;
    }
    clingo_program_t *prg = nullptr;
    if (!clingo_program_new(lib, log, &prg)) {
        return py_handle_error();
    }
    auto guard = Guard<clingo_program_t *, clingo_program_free>(prg);

    ParseData data{prg, &o->theory};
    if (!clingo_ast_parse_files(lib, files.data(), files.size(), ctl, log, parse_rewrite_cb, &data)) {
        return py_handle_error();
    }
    if (!clingo_control_join(ctl, prg)) {
        return py_handle_error();
    }

    Py_RETURN_NONE;
}

auto py_theory_register_options(PyObject *self, PyObject *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    auto *mod = get_state_from_self(self);
    if (mod == nullptr) {
        return nullptr;
    }
    clingo_options_t *opt = py_app_options_check(mod->app_options_type, arg);
    if (opt == nullptr) {
        return nullptr;
    }
    if (o->theory.register_options == nullptr) {
        Py_RETURN_NONE;
    }
    if (!o->theory.register_options(o->theory.self, opt)) {
        return py_handle_error();
    }
    Py_RETURN_NONE;
}

auto py_theory_validate_options(PyObject *self, [[maybe_unused]] PyObject *args) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    if ((o->theory.validate_options != nullptr) && (!o->theory.validate_options(o->theory.self))) {
        return py_handle_error();
    }

    Py_RETURN_NONE;
}

auto py_theory_prepare(PyObject *self, PyObject *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    auto *ctl = control_arg(self, o->serial, arg);
    if (ctl == nullptr) {
        return nullptr;
    }
    if (!py_control_keep(arg, self)) {
        return nullptr;
    }
    if (o->theory.prepare == nullptr) {
        Py_RETURN_NONE;
    }
    if (!o->theory.prepare(o->theory.self, ctl)) {
        return py_handle_error();
    }

    Py_RETURN_NONE;
}

auto py_theory_on_model(PyObject *self, PyObject *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    auto const *model = py_model_get(state->model_type, arg, true);
    if (model == nullptr) {
        return nullptr;
    }
    if (o->theory.on_model == nullptr) {
        Py_RETURN_NONE;
    }
    if (!o->theory.on_model(o->theory.self, const_cast<clingo_model_t *>(model))) {
        return py_handle_error();
    }
    Py_RETURN_NONE;
}

auto py_theory_on_stats(PyObject *self, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *step = unset_arg();
    PyObject *accu = unset_arg();
    if (!parse_args("on_stats", {"step", "accu"}, {}, args, nargs, {&step, &accu})) {
        return nullptr;
    }
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }

    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }

    clingo_stats_t *stats = nullptr;
    if (!py_stats_get(state->stats_type, step, &stats, nullptr)) {
        return nullptr;
    }

    if (o->theory.on_stats == nullptr) {
        Py_RETURN_NONE;
    }
    if (!o->theory.on_stats(o->theory.self, stats)) {
        return py_handle_error();
    }
    Py_RETURN_NONE;
}

auto py_theory_value(PyObject *self, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *thread_id_obj = unset_arg();
    PyObject *symbol_obj = unset_arg();
    if (!parse_args("value", {"thread_id", "symbol"}, {}, args, nargs, {&thread_id_obj, &symbol_obj})) {
        return nullptr;
    }
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }

    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }

    uint32_t thread_id = 0;
    if (!parse_num(thread_id_obj, &thread_id, "thread_id")) {
        return nullptr;
    }

    clingo_symbol_t symbol = 0;
    if (!parse_symbol(state, o->serial, symbol_obj, &symbol, "symbol")) {
        return nullptr;
    }

    if (o->theory.lookup_symbol == nullptr || o->theory.assignment_get_value == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "lookup_symbol or assignment_get_value not implemented");
        return nullptr;
    }

    size_t index = 0;
    bool found = false;
    if (!o->theory.lookup_symbol(o->theory.self, symbol, &index, &found)) {
        return py_handle_error();
    }
    if (!found) {
        Py_RETURN_NONE;
    }

    auto value = ValueGuard{};
    if (!o->theory.assignment_get_value(o->theory.self, thread_id, index, nullptr, &value.get(), &found)) {
        return py_handle_error();
    }
    if (!found) {
        Py_RETURN_NONE;
    }
    return py_value_to_object(state, o->serial, value.get());
}

auto py_theory_assignment(PyObject *self, PyObject *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }

    auto *state = get_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }

    uint32_t thread_id = 0;
    if (!parse_num(arg, &thread_id, "thread_id")) {
        return nullptr;
    }

    if (o->theory.assignment_next == nullptr || o->theory.assignment_get_value == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "assignment not implemented");
        return nullptr;
    }

    return py_theory_assignment_new(state->assignment_type, self, thread_id);
}

auto py_theory_get_version(PyObject *self, [[maybe_unused]] void *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    if (o->theory.info == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "info not implemented");
        return nullptr;
    }

    int major = 0;
    int minor = 0;
    int revision = 0;
    if (!o->theory.info(o->theory.self, nullptr, &major, &minor, &revision, nullptr)) {
        return py_handle_error();
    }
    return Py_BuildValue("(iii)", major, minor, revision);
}

auto py_theory_get_name(PyObject *self, [[maybe_unused]] void *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    if (o->theory.info == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "info not implemented");
        return nullptr;
    }

    clingo_string_t name;
    if (!o->theory.info(o->theory.self, &name, nullptr, nullptr, nullptr, nullptr)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(name.data, static_cast<Py_ssize_t>(name.size));
}

auto py_theory_get_commit_hash(PyObject *self, [[maybe_unused]] void *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    if (o->theory.info == nullptr) {
        PyErr_SetString(PyExc_NotImplementedError, "info not implemented");
        return nullptr;
    }

    clingo_string_t hash;
    if (!o->theory.info(o->theory.self, nullptr, nullptr, nullptr, nullptr, &hash)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(hash.data, static_cast<Py_ssize_t>(hash.size));
}

auto py_theory_get_has_assignment(PyObject *self, [[maybe_unused]] void *arg) -> PyObject * {
    auto *o = py_theory_check(self);
    if (o == nullptr) {
        return nullptr;
    }
    auto ok = o->theory.assignment_next != nullptr && o->theory.assignment_get_value != nullptr;
    if (ok) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

auto py_theory_assignment_methods = std::array{
    PyMethodDef{"get", py_theory_assignment_get, METH_O, PyDoc_STR("")},
    PyMethodDef{nullptr, nullptr, 0, nullptr},
};

auto py_theory_assignment_slots = std::array{
    PyType_Slot{Py_tp_doc, PyDoc_STR(const_cast<char *>("Assignment of theory values."))},
    PyType_Slot{Py_tp_methods, py_theory_assignment_methods.data()},
    PyType_Slot{Py_tp_iter, reinterpret_cast<void *>(py_theory_assignment_iter)},
    PyType_Slot{Py_tp_traverse, reinterpret_cast<void *>(py_theory_assignment_traverse)},
    PyType_Slot{Py_tp_clear, reinterpret_cast<void *>(py_theory_assignment_clear)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(free_object)},
    PyType_Slot{Py_mp_subscript, reinterpret_cast<void *>(py_theory_assignment_at)},
    PyType_Slot{0, nullptr},
};

auto py_theory_assignment_spec = PyType_Spec{
    "clingo.theory.TheoryAssignment",
    sizeof(PyTheoryAssignmentObject),
    0,
    Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC | Py_TPFLAGS_DISALLOW_INSTANTIATION,
    py_theory_assignment_slots.data(),
};

auto py_theory_methods = std::array{
    PyMethodDef{"register", py_theory_register, METH_O, PyDoc_STR("")},
    PyMethodDef{"rewrite", method_cast(py_theory_rewrite), METH_FASTCALL, PyDoc_STR("")},
    PyMethodDef{
        "rewrite_string",
        method_cast(py_theory_rewrite_string),
        METH_FASTCALL,
        PyDoc_STR(""),
    },
    PyMethodDef{
        "rewrite_files",
        method_cast(py_theory_rewrite_files),
        METH_FASTCALL,
        PyDoc_STR(""),
    },
    PyMethodDef{"register_options", py_theory_register_options, METH_O, PyDoc_STR("")},
    PyMethodDef{"validate_options", py_theory_validate_options, METH_NOARGS, PyDoc_STR("")},
    PyMethodDef{"prepare", py_theory_prepare, METH_O, PyDoc_STR("")},
    PyMethodDef{"on_model", py_theory_on_model, METH_O, PyDoc_STR("")},
    PyMethodDef{"on_stats", method_cast(py_theory_on_stats), METH_FASTCALL, PyDoc_STR("")},
    PyMethodDef{"value", method_cast(py_theory_value), METH_FASTCALL, PyDoc_STR("")},
    PyMethodDef{"assignment", py_theory_assignment, METH_O, PyDoc_STR("")},
    PyMethodDef{nullptr, nullptr, 0, nullptr},
};

auto py_theory_getset = std::array{
    PyGetSetDef{"version", py_theory_get_version, nullptr, PyDoc_STR(""), nullptr},
    PyGetSetDef{"name", py_theory_get_name, nullptr, PyDoc_STR(""), nullptr},
    PyGetSetDef{"commit_hash", py_theory_get_commit_hash, nullptr, PyDoc_STR(""), nullptr},
    PyGetSetDef{"has_assignment", py_theory_get_has_assignment, nullptr, PyDoc_STR(""), nullptr},
    PyGetSetDef{nullptr, nullptr, nullptr, nullptr, nullptr},
};

auto py_theory_slots = std::array{
    PyType_Slot{
        Py_tp_doc,
        PyDoc_STR(const_cast<char *>("Object to call functions from a C-library implementing a custom theory.")),
    },
    PyType_Slot{Py_tp_init, reinterpret_cast<void *>(py_theory_init)},
    PyType_Slot{Py_tp_new, reinterpret_cast<void *>(PyType_GenericNew)},
    PyType_Slot{Py_tp_dealloc, reinterpret_cast<void *>(py_theory_dealloc)},
    PyType_Slot{Py_tp_traverse, reinterpret_cast<void *>(py_theory_traverse)},
    PyType_Slot{Py_tp_methods, py_theory_methods.data()},
    PyType_Slot{Py_tp_getset, py_theory_getset.data()},
    PyType_Slot{0, nullptr},
};

auto py_theory_spec = PyType_Spec{
    "clingo.theory.Theory", sizeof(PyTheoryObject), 0, Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC, py_theory_slots.data(),
};

auto theory_module_traverse(PyObject *module, visitproc visit, void *arg) -> int {
    auto *state = static_cast<TheoryModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        return 0;
    }
    Py_VISIT(state->symbol_type);
    Py_VISIT(state->stats_type);
    Py_VISIT(state->model_type);
    Py_VISIT(state->app_options_type);
    Py_VISIT(state->theory_type);
    Py_VISIT(state->assignment_type);
    Py_VISIT(state->assignment_iter_type);
    Py_VISIT(state->control_type);
    Py_VISIT(state->lib_type);
    Py_VISIT(state->ast_type);
    return 0;
}

auto theory_module_clear(PyObject *module) -> int {
    auto *state = static_cast<TheoryModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        return 0;
    }
    Py_CLEAR(state->symbol_type);
    Py_CLEAR(state->stats_type);
    Py_CLEAR(state->model_type);
    Py_CLEAR(state->app_options_type);
    Py_CLEAR(state->theory_type);
    Py_CLEAR(state->assignment_type);
    Py_CLEAR(state->assignment_iter_type);
    Py_CLEAR(state->control_type);
    Py_CLEAR(state->lib_type);
    Py_CLEAR(state->ast_type);
    return 0;
}

void theory_module_free(void *module) {
    theory_module_clear(static_cast<PyObject *>(module));
}

PyModuleDef theory_def = {
    PyModuleDef_HEAD_INIT,
    "clingo.theory",
    PyDoc_STR("This module allows for using theories implemented in C from Python."),
    static_cast<Py_ssize_t>(sizeof(TheoryModuleState)),
    nullptr,
    nullptr,
    theory_module_traverse,
    theory_module_clear,
    theory_module_free,
};

} // namespace

auto py_theory_type() -> PyObject * {
    auto mod = steal(PyImport_ImportModule("clingo.theory"));
    if (mod.get() == nullptr) {
        return nullptr;
    }
    auto *state = get_state(mod.get());
    if (state == nullptr) {
        return nullptr;
    }
    if (state->theory_type == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "clingo.theory module is not initialized");
        return nullptr;
    }
    return Py_NewRef(state->theory_type);
}

auto py_theory_get(PyObject *type, uint64_t serial, PyObject *obj) -> clingo_theory_t const * {
    if (PyObject_TypeCheck(obj, reinterpret_cast<PyTypeObject *>(type)) == 0) {
        PyErr_SetString(PyExc_TypeError, "expected clingo.theory.Theory");
        return nullptr;
    }
    auto *o = py_theory_check(obj);
    if (o == nullptr || !py_library_check(serial, o->serial, "theory")) {
        return nullptr;
    }
    return &o->theory;
}

auto create_theory(PyObject *parent) -> PyObject * {
    auto theory_mod = PyGuard{nullptr};
    if (!add_submodule(parent, &theory_def, &theory_mod.get())) {
        return nullptr;
    }
    auto *state = get_state(theory_mod.get());
    if (state == nullptr ||
        !add_type(theory_mod.get(), "_TheoryAssignmentIter", &py_theory_assignment_iter_spec,
                  &state->assignment_iter_type) ||
        !add_type(theory_mod.get(), "TheoryAssignment", &py_theory_assignment_spec, &state->assignment_type) ||
        !add_type(theory_mod.get(), "Theory", &py_theory_spec, &state->theory_type)) {
        return nullptr;
    }
    return theory_mod.release();
}

auto link_theory(PyObject *mod) -> bool {
    static constexpr auto imports = std::array{
        TypeImport<TheoryModuleState>{&TheoryModuleState::lib_type, &py_library_type},
        TypeImport<TheoryModuleState>{&TheoryModuleState::ast_type, &py_ast_type},
        TypeImport<TheoryModuleState>{&TheoryModuleState::symbol_type, &py_symbol_type},
        TypeImport<TheoryModuleState>{&TheoryModuleState::stats_type, &py_stats_type},
        TypeImport<TheoryModuleState>{&TheoryModuleState::model_type, &py_model_type},
        TypeImport<TheoryModuleState>{&TheoryModuleState::app_options_type, &py_app_options_type},
        TypeImport<TheoryModuleState>{&TheoryModuleState::control_type, &py_control_type},
    };
    auto *state = get_state(mod);
    return state != nullptr && import_types(state, imports);
}

} // namespace PyClingo
