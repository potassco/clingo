#define PY_SSIZE_T_CLEAN

#include "symbol.hh"

#include <utility>

namespace PyClingo {

namespace {

constexpr auto symbol_type_members = std::array<IntEnumMember, 6>{
    IntEnumMember{"Number", static_cast<int>(clingo_symbol_type_number)},
    IntEnumMember{"Infimum", static_cast<int>(clingo_symbol_type_infimum)},
    IntEnumMember{"Supremum", static_cast<int>(clingo_symbol_type_supremum)},
    IntEnumMember{"String", static_cast<int>(clingo_symbol_type_string)},
    IntEnumMember{"Tuple", static_cast<int>(clingo_symbol_type_tuple)},
    IntEnumMember{"Function", static_cast<int>(clingo_symbol_type_function)},
};

constexpr size_t symbol_type_count = symbol_type_members.size();

using PySymbolObject = struct {
    PyObject_HEAD
    clingo_symbol_t sym;
    //! The serial number of the library the symbol was created with (see py_library_check).
    uint64_t serial;
};

struct SymbolModuleState {
    PyObject *lib_type{nullptr};
    PyObject *symbol_type{nullptr};
    PyObject *symbol_type_enum{nullptr};
    std::array<PyObject *, symbol_type_count> vals{};
};

auto get_symbol_module_state(PyObject *module) -> SymbolModuleState * {
    auto *state = static_cast<SymbolModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "symbol module state is unavailable");
        return nullptr;
    }
    return state;
}

auto get_symbol_module_state_from_self(PyObject *self) -> SymbolModuleState * {
    PyObject *mod = PyType_GetModule(Py_TYPE(self));
    if (mod == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "failed to resolve symbol module");
        return nullptr;
    }
    return get_symbol_module_state(mod);
}

// ---------- helpers ----------

auto symbol_type(clingo_symbol_t sym) -> clingo_symbol_type_e {
    return static_cast<clingo_symbol_type_e>(clingo_symbol_type(sym));
}

auto symbol_args_list(PyObject *type, uint64_t serial, clingo_symbol_t sym) -> PyObject * {
    clingo_symbol_t const *args = nullptr;
    size_t size = 0;
    if (!clingo_symbol_arguments(sym, &args, &size)) {
        return py_handle_error();
    }
    auto list = steal(PyList_New(static_cast<Py_ssize_t>(size)));
    if (list.get() == nullptr) {
        return nullptr;
    }
    size_t i = 0;
    for (clingo_symbol_t arg : std::span{args, size}) {
        PyObject *it = py_symbol_new(type, serial, arg, true);
        if (it == nullptr) {
            return nullptr;
        }
        if (PyList_SetItem(list.get(), static_cast<Py_ssize_t>(i), it) < 0) {
            return nullptr;
        }
        ++i;
    }
    return list.release();
}

auto cast_symbol(PyObject *self) -> PySymbolObject * {
    return reinterpret_cast<PySymbolObject *>(self);
}

auto check_symbol(PyObject *obj, PyObject *symbol_type) -> PySymbolObject * {
    if (Py_IS_TYPE(obj, reinterpret_cast<PyTypeObject *>(symbol_type)) == 0) {
        return nullptr;
    }
    return cast_symbol(obj);
}

void py_symbol_dealloc(PyObject *self) {
    clingo_symbol_release(cast_symbol(self)->sym);
    auto *type = Py_TYPE(self);
    PyObject_Free(self);
    Py_DECREF(type);
}

auto py_symbol_str(PyObject *self) -> PyObject * {
    auto *s = cast_symbol(self);
    auto bld = Guard<clingo_string_builder_t *, clingo_string_builder_free>{nullptr};
    if (!clingo_string_builder_new(&bld.get())) {
        return py_handle_error();
    }
    if (!clingo_symbol_to_string(s->sym, bld.get())) {
        return py_handle_error();
    }
    clingo_string_t str;
    if (!clingo_string_builder_string(bld.get(), &str)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(str.data, static_cast<Py_ssize_t>(str.size));
}

auto string_escape(clingo_string_builder_t *bld, clingo_string_t value) -> bool {
    auto str = steal(PyUnicode_FromStringAndSize(value.data, static_cast<Py_ssize_t>(value.size)));
    if (str.get() == nullptr) {
        auto msg = std::string_view{"failed to create string"};
        clingo_set_error(clingo_result_runtime, msg.data(), msg.size());
        PyErr_Clear();
        return false;
    }
    auto rep = steal(PyObject_Repr(str.get()));
    if (rep.get() == nullptr) {
        auto msg = std::string_view{"failed to create string representation"};
        clingo_set_error(clingo_result_runtime, msg.data(), msg.size());
        PyErr_Clear();
        return false;
    }
    Py_ssize_t size = 0;
    auto const *val = PyUnicode_AsUTF8AndSize(rep.get(), &size);
    if (val == nullptr) {
        auto msg = std::string_view{"failed to convert string representation to UTF-8"};
        clingo_set_error(clingo_result_runtime, msg.data(), msg.size());
        PyErr_Clear();
        return false;
    }
    return clingo_string_builder_append(bld, val, static_cast<size_t>(size));
}

auto symbol_build_repr(clingo_string_builder_t *bld, clingo_symbol_t sym) -> bool;

auto symbol_build_repr_tuple(clingo_string_builder_t *bld, clingo_symbol_t sym) -> bool {
    clingo_symbol_t const *args = nullptr;
    size_t size = 0;
    if (!clingo_symbol_arguments(sym, &args, &size)) {
        return false;
    }
    auto pre = std::string_view{"["};
    auto pst = std::string_view{"]"};
    auto cmm = std::string_view{","};
    if (!clingo_string_builder_append(bld, pre.data(), pre.size())) {
        return false;
    }
    bool sep = false;
    for (auto arg : std::span{args, size}) {
        if (sep) {
            if (!clingo_string_builder_append(bld, cmm.data(), cmm.size())) {
                return false;
            }
        } else {
            sep = true;
        }
        if (!symbol_build_repr(bld, arg)) {
            return false;
        }
    }
    return clingo_string_builder_append(bld, pst.data(), pst.size());
};

auto symbol_build_repr(clingo_string_builder_t *bld, clingo_symbol_t sym) -> bool {
    switch (symbol_type(sym)) {
        case clingo_symbol_type_infimum: {
            auto val = std::string_view{"Infimum"};
            return clingo_string_builder_append(bld, val.data(), val.size());
        }
        case clingo_symbol_type_supremum: {
            auto val = std::string_view{"Supremum"};
            return clingo_string_builder_append(bld, val.data(), val.size());
        }
        case clingo_symbol_type_number: {
            auto pre = std::string_view{"Number("};
            auto pst = std::string_view{")"};
            return clingo_string_builder_append(bld, pre.data(), pre.size()) && //
                   clingo_symbol_to_string(sym, bld) &&                         //
                   clingo_string_builder_append(bld, pst.data(), pst.size());
        }
        case clingo_symbol_type_string: {
            auto pre = std::string_view{"String("};
            auto pst = std::string_view{")"};
            clingo_string_t str;
            if (!clingo_symbol_string(sym, &str)) {
                return false;
            }
            return clingo_string_builder_append(bld, pre.data(), pre.size()) && //
                   string_escape(bld, str) &&                                   //
                   clingo_string_builder_append(bld, pst.data(), pst.size());
        }
        case clingo_symbol_type_tuple: {
            auto pre = std::string_view{"Tuple_("};
            auto pst = std::string_view{")"};
            return clingo_string_builder_append(bld, pre.data(), pre.size()) && //
                   symbol_build_repr_tuple(bld, sym) && clingo_string_builder_append(bld, pst.data(), pst.size());
        }
        case clingo_symbol_type_function: {
            auto pre = std::string_view{"Function("};
            auto pst = std::string_view{")"};
            auto cmm = std::string_view{","};
            clingo_string_t name;
            if (!clingo_symbol_name(sym, &name)) {
                return false;
            }
            bool pos = false;
            if (!clingo_symbol_is_positive(sym, &pos)) {
                return false;
            }
            auto sgn = std::string_view{pos ? "True" : "False"};
            return clingo_string_builder_append(bld, pre.data(), pre.size()) && //
                   string_escape(bld, name) &&                                  //
                   clingo_string_builder_append(bld, cmm.data(), cmm.size()) && //
                   symbol_build_repr_tuple(bld, sym) &&                         //
                   clingo_string_builder_append(bld, cmm.data(), cmm.size()) && //
                   clingo_string_builder_append(bld, sgn.data(), sgn.size()) && //
                   clingo_string_builder_append(bld, pst.data(), pst.size());
        }
    }
    // cannot happen
    auto msg = std::string_view{"invalid symbol type"};
    return clingo_set_error(clingo_result_runtime, msg.data(), msg.size());
};

auto py_symbol_repr(PyObject *self) -> PyObject * {
    auto *s = cast_symbol(self);
    auto bld = Guard<clingo_string_builder_t *, clingo_string_builder_free>();
    if (!clingo_string_builder_new(&bld.get())) {
        return py_handle_error();
    }
    if (!symbol_build_repr(bld.get(), s->sym)) {
        return py_handle_error();
    }
    clingo_string_t str;
    if (!clingo_string_builder_string(bld.get(), &str)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(str.data, static_cast<Py_ssize_t>(str.size));
}

auto py_symbol_hash(PyObject *self) -> Py_hash_t {
    auto *s = cast_symbol(self);
    return py_hash(clingo_symbol_hash(s->sym));
}

auto py_symbol_richcompare(PyObject *a, PyObject *b, int op) -> PyObject * {
    if (PyObject_TypeCheck(b, Py_TYPE(a)) == 0) {
        Py_RETURN_NOTIMPLEMENTED;
    }

    auto *sa = cast_symbol(a);
    auto *sb = cast_symbol(b);

    bool res = false;
    switch (op) {
        case Py_EQ:
            res = clingo_symbol_equal(sa->sym, sb->sym);
            break;
        case Py_NE:
            res = !clingo_symbol_equal(sa->sym, sb->sym);
            break;
        case Py_LT:
            res = clingo_symbol_compare(sa->sym, sb->sym) < 0;
            break;
        case Py_LE:
            res = clingo_symbol_compare(sa->sym, sb->sym) <= 0;
            break;
        case Py_GT:
            res = clingo_symbol_compare(sa->sym, sb->sym) > 0;
            break;
        case Py_GE:
            res = clingo_symbol_compare(sa->sym, sb->sym) >= 0;
            break;
        default:
            Py_RETURN_NOTIMPLEMENTED;
    }
    if (res) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

auto py_symbol_match(PyObject *self, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames) -> PyObject * {
    auto *s = cast_symbol(self);
    if (nargs > 0 && PyUnicode_Check(args[0]) != 0) {
        PyObject *name_obj = unset_arg();
        PyObject *arity_obj{};
        PyObject *pos_obj{};
        if (!parse_args("match", {"name"}, {"arity", "is_positive"}, args, nargs, kwnames,
                        {&name_obj, &arity_obj, &pos_obj})) {
            return nullptr;
        }
        std::string_view name;
        Py_ssize_t arity = 0;
        auto is_positive = true;
        if (!parse_str(name_obj, &name, "name") || !parse_num(arity_obj, &arity, "arity") ||
            !parse_bool(pos_obj, &is_positive)) {
            return nullptr;
        }
        if (symbol_type(s->sym) != clingo_symbol_type_function) {
            Py_RETURN_FALSE;
        }
        clingo_string_t n;
        clingo_symbol_t const *fn_args = nullptr;
        size_t fn_arity = 0;
        bool fn_pos = false;
        if (!clingo_symbol_name(s->sym, &n) || !clingo_symbol_arguments(s->sym, &fn_args, &fn_arity) ||
            !clingo_symbol_is_positive(s->sym, &fn_pos)) {
            return py_handle_error();
        }
        if (std::string_view(n.data, n.size) == name && std::cmp_equal(arity, fn_arity) && fn_pos == is_positive) {
            Py_RETURN_TRUE;
        }
        Py_RETURN_FALSE;
    }
    PyObject *arity_obj{};
    if (!parse_args("match", {}, {"arity"}, args, nargs, kwnames, {&arity_obj})) {
        return nullptr;
    }
    Py_ssize_t arity = 0;
    if (!parse_num(arity_obj, &arity, "arity")) {
        return nullptr;
    }
    if (symbol_type(s->sym) != clingo_symbol_type_tuple) {
        Py_RETURN_FALSE;
    }
    clingo_symbol_t const *tuple_args = nullptr;
    size_t tuple_arity = 0;
    if (!clingo_symbol_arguments(s->sym, &tuple_args, &tuple_arity)) {
        return py_handle_error();
    }
    if (std::cmp_equal(tuple_arity, arity)) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

auto py_symbol_get_signature(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *s = cast_symbol(self);
    if (symbol_type(s->sym) != clingo_symbol_type_function) {
        Py_RETURN_NONE;
    }
    clingo_string_t name;
    clingo_symbol_t const *args = nullptr;
    size_t arity = 0;
    bool pos = false;
    if (!clingo_symbol_name(s->sym, &name) || !clingo_symbol_arguments(s->sym, &args, &arity) ||
        !clingo_symbol_is_positive(s->sym, &pos)) {
        return py_handle_error();
    }
    return Py_BuildValue("(s#nO)", name.data, static_cast<Py_ssize_t>(name.size), static_cast<Py_ssize_t>(arity),
                         pos ? Py_True : Py_False);
}

auto py_symbol_get_type(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *state = get_symbol_module_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    auto idx = static_cast<size_t>(symbol_type(cast_symbol(self)->sym));
    assert(idx < state->vals.size());
    auto *obj = state->vals[idx];
    if (obj == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "symbol type cache missing");
        return nullptr;
    }
    return Py_NewRef(obj);
}

auto py_symbol_get_number(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *s = cast_symbol(self);
    if (symbol_type(s->sym) != clingo_symbol_type_number) {
        PyErr_SetString(PyExc_ValueError, "symbol is not a number");
        return nullptr;
    }
    int32_t num = 0;
    if (clingo_symbol_number(s->sym, &num)) {
        return PyLong_FromLong(num);
    }
    clingo_clear_error();
    auto str = steal(py_symbol_str(self));
    if (str.get() == nullptr) {
        return nullptr;
    }
    return PyNumber_Long(str.get());
}

auto py_symbol_get_string(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *s = cast_symbol(self);
    if (symbol_type(s->sym) != clingo_symbol_type_string) {
        PyErr_SetString(PyExc_ValueError, "symbol is not a string");
        return nullptr;
    }
    clingo_string_t str;
    if (!clingo_symbol_string(s->sym, &str)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(str.data, static_cast<Py_ssize_t>(str.size));
}

auto py_symbol_get_name(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *s = cast_symbol(self);
    if (symbol_type(s->sym) != clingo_symbol_type_function) {
        PyErr_SetString(PyExc_ValueError, "symbol is not a function");
        return nullptr;
    }
    clingo_string_t name;
    if (!clingo_symbol_name(s->sym, &name)) {
        return py_handle_error();
    }
    return PyUnicode_FromStringAndSize(name.data, static_cast<Py_ssize_t>(name.size));
}

auto py_symbol_get_arguments(PyObject *self, [[maybe_unused]] void *closule) -> PyObject * {
    auto *s = cast_symbol(self);
    auto t = symbol_type(s->sym);
    if (t != clingo_symbol_type_tuple && t != clingo_symbol_type_function) {
        PyErr_SetString(PyExc_ValueError, "symbol is not a tuple or function");
        return nullptr;
    }
    auto *state = get_symbol_module_state_from_self(self);
    if (state == nullptr) {
        return nullptr;
    }
    return symbol_args_list(state->symbol_type, s->serial, s->sym);
}

auto py_symbol_get_arity(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *s = cast_symbol(self);
    auto t = symbol_type(s->sym);
    if (t != clingo_symbol_type_tuple && t != clingo_symbol_type_function) {
        PyErr_SetString(PyExc_ValueError, "symbol is not a tuple or function");
        return nullptr;
    }
    clingo_symbol_t const *args = nullptr;
    size_t size = 0;
    if (!clingo_symbol_arguments(s->sym, &args, &size)) {
        return py_handle_error();
    }
    return PyLong_FromSize_t(size);
}

auto py_symbol_get_is_positive(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    auto *s = cast_symbol(self);
    auto t = symbol_type(s->sym);
    if (t != clingo_symbol_type_number && t != clingo_symbol_type_function) {
        PyErr_SetString(PyExc_ValueError, "symbol is not a number or function");
        return nullptr;
    }
    bool pos = false;
    if (!clingo_symbol_is_positive(s->sym, &pos)) {
        return py_handle_error();
    }
    if (pos) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

auto py_symbol_get_is_negative(PyObject *self, [[maybe_unused]] void *closure) -> PyObject * {
    PyObject *pos = py_symbol_get_is_positive(self, closure);
    if (pos == nullptr) {
        return nullptr;
    }
    int truth = PyObject_IsTrue(pos);
    Py_DECREF(pos);
    if (truth < 0) {
        return nullptr;
    }
    if (truth == 0) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

auto py_number(PyObject *module, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *num_obj = unset_arg();
    if (!parse_args("Number", {"lib", "number"}, {}, args, nargs, {&lib_obj, &num_obj})) {
        return nullptr;
    }

    auto *state = get_symbol_module_state(module);
    if (state == nullptr) {
        return nullptr;
    }

    int overflow = 0;
    long val = PyLong_AsLongAndOverflow(num_obj, &overflow);
    if (PyErr_Occurred() != nullptr) {
        return nullptr;
    }

    clingo_symbol_t sym = 0;
    // NOTE: small numbers are not stored in a library
    uint64_t serial = 0;
    if (overflow == 0 && std::numeric_limits<int32_t>::min() <= val && val <= std::numeric_limits<int32_t>::max()) {
        sym = clingo_symbol_create_number(static_cast<int32_t>(val));
    } else {
        auto num_str = steal(PyObject_Str(num_obj));
        if (num_str.get() == nullptr) {
            return nullptr;
        }
        Py_ssize_t n = 0;
        const char *s = PyUnicode_AsUTF8AndSize(num_str.get(), &n);
        if (s == nullptr) {
            return nullptr;
        }

        auto *lib = py_library_get(state->lib_type, lib_obj);
        if (lib == nullptr) {
            return nullptr;
        }
        serial = clingo_lib_get_serial(lib);
        if (!clingo_symbol_create_number_str(lib, s, static_cast<size_t>(n), &sym)) {
            return py_handle_error();
        }
    }

    return py_symbol_new(state->symbol_type, serial, sym, false);
}

auto py_string(PyObject *module, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *str_obj = unset_arg();
    if (!parse_args("String", {"lib", "string"}, {}, args, nargs, {&lib_obj, &str_obj})) {
        return nullptr;
    }
    std::string_view str;
    if (!parse_str(str_obj, &str, "string")) {
        return nullptr;
    }

    auto *state = get_symbol_module_state(module);
    if (state == nullptr) {
        return nullptr;
    }
    auto *lib = py_library_get(state->lib_type, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }

    clingo_symbol_t sym = 0;
    if (!clingo_symbol_create_string(lib, str.data(), str.size(), &sym)) {
        return py_handle_error();
    }
    return py_symbol_new(state->symbol_type, clingo_lib_get_serial(lib), sym, false);
}

struct SymbolSeq {
    SymbolSeq() = default;
    SymbolSeq(SymbolSeq const &) = delete;
    auto operator=(SymbolSeq const &) -> SymbolSeq & = delete;
    SymbolSeq(SymbolSeq &&other) noexcept = delete;
    auto operator=(SymbolSeq &&other) noexcept -> SymbolSeq & = delete;

    ~SymbolSeq() {
        if (data != nullptr) {
            PyMem_Free(data);
        }
    }

    clingo_symbol_t *data{nullptr};
    size_t size{0};
};

auto py_symbol_sequence(PyObject *obj, PyObject *symbol_type, uint64_t serial, SymbolSeq &out) -> bool {
    auto seq = steal(PySequence_Tuple(obj));
    if (seq.get() == nullptr) {
        if (PyErr_ExceptionMatches(PyExc_TypeError) != 0) {
            PyErr_Clear();
            PyErr_SetString(PyExc_TypeError, "arguments must be a sequence of Symbol");
        }
        return false;
    }

    auto n = PyTuple_Size(seq.get());
    if (n < 0) {
        return false;
    }
    out.size = static_cast<size_t>(n);

    if (out.size > 0) {
        out.data = static_cast<clingo_symbol_t *>(PyMem_Malloc(sizeof(clingo_symbol_t) * out.size));
        if (out.data == nullptr) {
            PyErr_NoMemory();
            return false;
        }
    }

    auto *it = out.data;
    for (Py_ssize_t i = 0; i < n; ++i) {
        auto *item = PyTuple_GetItem(seq.get(), i); // borrowed, tuple-owned
        if (item == nullptr) {
            return false;
        }
        auto *s = check_symbol(item, symbol_type);
        if (s == nullptr) {
            PyErr_SetString(PyExc_TypeError, "arguments must contain only Symbol");
            return false;
        }
        if (!py_library_check(serial, s->serial, "symbol")) {
            return false;
        }
        *it++ = s->sym;
    }
    return true;
}

auto py_tuple(PyObject *module, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *args_obj = unset_arg();
    if (!parse_args("Tuple_", {"lib", "arguments"}, {}, args, nargs, {&lib_obj, &args_obj})) {
        return nullptr;
    }

    auto *state = get_symbol_module_state(module);
    if (state == nullptr) {
        return nullptr;
    }

    auto *lib = py_library_get(state->lib_type, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }

    SymbolSeq syms;
    if (!py_symbol_sequence(args_obj, state->symbol_type, clingo_lib_get_serial(lib), syms)) {
        return nullptr;
    }
    clingo_symbol_t sym = 0;
    if (!clingo_symbol_create_tuple(lib, syms.data, syms.size, &sym)) {
        return py_handle_error();
    }
    return py_symbol_new(state->symbol_type, clingo_lib_get_serial(lib), sym, false);
}

auto py_function(PyObject *module, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *name_obj = unset_arg();
    PyObject *args_obj{};
    PyObject *pos_obj{};
    if (!parse_args("Function", {"lib", "name"}, {"arguments", "is_positive"}, args, nargs, kwnames,
                    {&lib_obj, &name_obj, &args_obj, &pos_obj})) {
        return nullptr;
    }
    std::string_view name;
    auto is_positive = true;
    if (!parse_str(name_obj, &name, "name") || !parse_bool(pos_obj, &is_positive)) {
        return nullptr;
    }

    auto *state = get_symbol_module_state(module);
    if (state == nullptr) {
        return nullptr;
    }

    auto *lib = py_library_get(state->lib_type, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }

    SymbolSeq syms;
    if (args_obj != nullptr && !py_symbol_sequence(args_obj, state->symbol_type, clingo_lib_get_serial(lib), syms)) {
        return nullptr;
    }
    clingo_symbol_t sym = 0;
    if (!clingo_symbol_create_function(lib, name.data(), name.size(), syms.data, syms.size, is_positive, &sym)) {
        return py_handle_error();
    }
    return py_symbol_new(state->symbol_type, clingo_lib_get_serial(lib), sym, false);
}

auto py_parse_term(PyObject *module, PyObject *const *args, Py_ssize_t nargs, PyObject *kwnames) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *str_obj = unset_arg();
    PyObject *logger = Py_None;
    if (!parse_args("parse_term", {"lib", "string"}, {"logger"}, args, nargs, kwnames, {&lib_obj, &str_obj, &logger})) {
        return nullptr;
    }
    std::string_view str;
    if (!parse_str(str_obj, &str, "string")) {
        return nullptr;
    }

    auto *state = get_symbol_module_state(module);
    if (state == nullptr) {
        return nullptr;
    }
    auto *lib = py_library_get(state->lib_type, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }

    auto data = steal(py_logger_data(state->lib_type, logger));
    if (data.get() == nullptr) {
        return nullptr;
    }
    auto *logger_data = data.get() != Py_None ? data.get() : nullptr;
    clingo_symbol_t sym = 0;
    if (!clingo_parse_term(lib, str.data(), str.size(), logger_data != nullptr ? py_logger_c(false) : nullptr,
                           logger_data, &sym)) {
        return py_handle_error();
    }
    return py_symbol_new(state->symbol_type, clingo_lib_get_serial(lib), sym, false);
}

auto py_import_symbol(PyObject *module, PyObject *const *args, Py_ssize_t nargs) -> PyObject * {
    PyObject *lib_obj = unset_arg();
    PyObject *sym_obj = unset_arg();
    if (!parse_args("import_symbol", {"lib", "symbol"}, {}, args, nargs, {&lib_obj, &sym_obj})) {
        return nullptr;
    }
    auto *state = get_symbol_module_state(module);
    if (state == nullptr) {
        return nullptr;
    }
    auto *lib = py_library_get(state->lib_type, lib_obj);
    if (lib == nullptr) {
        return nullptr;
    }
    auto *s = check_symbol(sym_obj, state->symbol_type);
    if (s == nullptr) {
        PyErr_SetString(PyExc_TypeError, "expected clingo.symbol.Symbol");
        return nullptr;
    }
    clingo_symbol_t sym = 0;
    if (!clingo_symbol_import(lib, s->sym, &sym)) {
        return py_handle_error();
    }
    return py_symbol_new(state->symbol_type, clingo_lib_get_serial(lib), sym, false);
}

auto py_symbol_methods = std::array{
    PyMethodDef{
        "match",
        method_cast(py_symbol_match),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Match functions or tuples against a given signature."),
    },
    PyMethodDef{nullptr, nullptr, 0, nullptr},
};

auto py_symbol_getset = std::array{
    PyGetSetDef{
        "signature",
        py_symbol_get_signature,
        nullptr,
        PyDoc_STR("The signature of the symbol."),
        nullptr,
    },
    PyGetSetDef{
        "type",
        py_symbol_get_type,
        nullptr,
        PyDoc_STR("The type of the symbol."),
        nullptr,
    },
    PyGetSetDef{
        "number",
        py_symbol_get_number,
        nullptr,
        PyDoc_STR("The numeric value of the symbol."),
        nullptr,
    },
    PyGetSetDef{
        "string",
        py_symbol_get_string,
        nullptr,
        PyDoc_STR("The string value of the symbol."),
        nullptr,
    },
    PyGetSetDef{
        "name",
        py_symbol_get_name,
        nullptr,
        PyDoc_STR("The name of a function symbol."),
        nullptr,
    },
    PyGetSetDef{
        "arguments",
        py_symbol_get_arguments,
        nullptr,
        PyDoc_STR("The arguments of a function or tuple symbol."),
        nullptr,
    },
    PyGetSetDef{
        "arity",
        py_symbol_get_arity,
        nullptr,
        PyDoc_STR("The arity of a function or tuple symbol."),
        nullptr,
    },
    PyGetSetDef{
        "is_positive",
        py_symbol_get_is_positive,
        nullptr,
        PyDoc_STR("Whether the symbol is positive, e.g., `1` or `p`."),
        nullptr,
    },
    PyGetSetDef{
        "is_negative",
        py_symbol_get_is_negative,
        nullptr,
        PyDoc_STR("Whether the symbol is negative, e.g., `-1` or `-p`."),
        nullptr,
    },
    PyGetSetDef{
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
    },
};

auto py_symbol_slots = std::array{
    PyType_Slot{
        Py_tp_doc,
        PyDoc_STR(const_cast<char *>("Class representing a clingo symbol.")),
    },
    PyType_Slot{
        Py_tp_dealloc,
        reinterpret_cast<void *>(py_symbol_dealloc),
    },
    PyType_Slot{
        Py_tp_str,
        reinterpret_cast<void *>(py_symbol_str),
    },
    PyType_Slot{
        Py_tp_repr,
        reinterpret_cast<void *>(py_symbol_repr),
    },
    PyType_Slot{
        Py_tp_methods,
        py_symbol_methods.data(),
    },
    PyType_Slot{
        Py_tp_getset,
        py_symbol_getset.data(),
    },
    PyType_Slot{
        Py_tp_hash,
        reinterpret_cast<void *>(py_symbol_hash),
    },
    PyType_Slot{
        Py_tp_richcompare,
        reinterpret_cast<void *>(py_symbol_richcompare),
    },
    PyType_Slot{
        0,
        nullptr,
    },
};

auto py_symbol_spec = PyType_Spec{
    "clingo.symbol.Symbol",
    sizeof(PySymbolObject),
    0,
    Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION | Py_TPFLAGS_IMMUTABLETYPE,
    py_symbol_slots.data(),
};

auto symbol_module_methods = std::array{
    PyMethodDef{
        "Number",
        method_cast(py_number),
        METH_FASTCALL,
        PyDoc_STR("Construct a numeric symbol given a number."),
    },
    PyMethodDef{
        "String",
        method_cast(py_string),
        METH_FASTCALL,
        PyDoc_STR("Construct a string symbol given a string."),
    },
    PyMethodDef{
        "Tuple_",
        method_cast(py_tuple),
        METH_FASTCALL,
        PyDoc_STR("Construct a tuple symbol."),
    },
    PyMethodDef{
        "Function",
        method_cast(py_function),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Construct a function symbol."),
    },
    PyMethodDef{
        "parse_term",
        method_cast(py_parse_term),
        METH_FASTCALL | METH_KEYWORDS,
        PyDoc_STR("Parse the given string using clingo's term parser for ground terms."),
    },
    PyMethodDef{
        "import_symbol",
        method_cast(py_import_symbol),
        METH_FASTCALL,
        PyDoc_STR("Import a symbol into the given library."),
    },
    PyMethodDef{
        nullptr,
        nullptr,
        0,
        nullptr,
    },
};

auto symbol_module_traverse(PyObject *module, visitproc visit, void *arg) -> int {
    auto *state = static_cast<SymbolModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        return 0;
    }
    for (auto &obj : state->vals) {
        Py_VISIT(obj);
    }
    Py_VISIT(state->lib_type);
    Py_VISIT(state->symbol_type);
    Py_VISIT(state->symbol_type_enum);
    return 0;
}

auto symbol_module_clear(PyObject *module) -> int {
    auto *state = static_cast<SymbolModuleState *>(PyModule_GetState(module));
    if (state == nullptr) {
        return 0;
    }
    for (auto &obj : state->vals) {
        Py_CLEAR(obj);
    }
    Py_CLEAR(state->lib_type);
    Py_CLEAR(state->symbol_type);
    Py_CLEAR(state->symbol_type_enum);
    return 0;
}

void symbol_module_free(void *module) {
    symbol_module_clear(static_cast<PyObject *>(module));
}

PyModuleDef symbol_def = {
    PyModuleDef_HEAD_INIT,
    "clingo.symbol",
    PyDoc_STR("Functions and classes for symbol manipulation."),
    static_cast<Py_ssize_t>(sizeof(SymbolModuleState)),
    symbol_module_methods.data(),
    nullptr,
    symbol_module_traverse,
    symbol_module_clear,
    symbol_module_free,
};

} // namespace

auto create_symbol(PyObject *parent) -> PyObject * {
    auto symbol = PyGuard{nullptr};
    if (!add_submodule(parent, &symbol_def, &symbol.get())) {
        return nullptr;
    }
    auto *state = get_symbol_module_state(symbol.get());
    if (state == nullptr ||
        !add_int_enum(symbol.get(), "SymbolType", symbol_type_members, &state->symbol_type_enum, state->vals) ||
        !add_type(symbol.get(), "Symbol", &py_symbol_spec, &state->symbol_type)) {
        return nullptr;
    }
    auto inf = steal(py_symbol_new(state->symbol_type, 0, clingo_symbol_create_infimum(), false));
    if (inf.get() == nullptr || PyModule_AddObjectRef(symbol.get(), "Infimum", inf.get()) < 0) {
        return nullptr;
    }
    auto sup = steal(py_symbol_new(state->symbol_type, 0, clingo_symbol_create_supremum(), false));
    if (sup.get() == nullptr || PyModule_AddObjectRef(symbol.get(), "Supremum", sup.get()) < 0) {
        return nullptr;
    }
    return symbol.release();
}

auto link_symbol(PyObject *mod) -> bool {
    static constexpr auto imports = std::array{
        TypeImport<SymbolModuleState>{
            &SymbolModuleState::lib_type,
            &py_library_type,
        },
    };
    auto *state = get_symbol_module_state(mod);
    return state != nullptr && import_types(state, imports);
}

auto py_symbol_type() -> PyObject * {
    auto mod = steal(PyImport_ImportModule("clingo.symbol"));
    if (mod.get() == nullptr) {
        return nullptr;
    }
    auto *state = get_symbol_module_state(mod.get());
    if (state == nullptr) {
        return nullptr;
    }
    if (state->symbol_type == nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "failed to resolve symbol type");
        return nullptr;
    }
    return Py_NewRef(state->symbol_type);
}

auto py_symbol_new(PyObject *type, uint64_t serial, clingo_symbol_t sym, bool acquire) -> PyObject * {
    auto *obj = PyObject_New(PySymbolObject, reinterpret_cast<PyTypeObject *>(type));
    if (obj == nullptr) {
        if (!acquire) {
            clingo_symbol_release(sym);
        }
        return nullptr;
    }
    if (acquire) {
        clingo_symbol_acquire(sym);
    }
    obj->sym = sym;
    obj->serial = serial;
    return reinterpret_cast<PyObject *>(obj);
}

auto py_symbol_get(PyObject *type, uint64_t serial, PyObject *obj, clingo_symbol_t *sym) -> bool {
    assert(type != nullptr && obj != nullptr && sym != nullptr);
    auto *s = check_symbol(obj, type);
    if (s == nullptr) {
        PyErr_SetString(PyExc_TypeError, "expected clingo.symbol.Symbol");
        return false;
    }
    if (!py_library_check(serial, s->serial, "symbol")) {
        return false;
    }
    *sym = s->sym;
    return true;
}

auto py_symbol_check(PyObject *type, uint64_t serial, PyObject *obj, clingo_symbol_t *sym) -> int {
    assert(sym != nullptr && type != nullptr && obj != nullptr);
    auto *s = check_symbol(obj, type);
    if (s == nullptr) {
        return 0;
    }
    if (!py_library_check(serial, s->serial, "symbol")) {
        return -1;
    }
    *sym = s->sym;
    return 1;
}

} // namespace PyClingo
