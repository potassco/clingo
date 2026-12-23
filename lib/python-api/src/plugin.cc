#include "clingo.hh"
#include "core.hh" // IWYU pragma: keep
#include "script.hh"

#include "plugin.hh"

#include <string_view>

extern "C" auto clingo_python_plugin(clingo_script_t *script, void **data) -> bool {
    // NOTE: the module has to be added before the interpreter is initialized,
    // which happens when the first script is executed
    static auto added = false;
    if (!added && Py_IsInitialized() == 0) {
        if (PyImport_AppendInittab("clingo", PyClingo::init_clingo) < 0) {
            constexpr auto msg = std::string_view{"adding the clingo module to the python interpreter failed"};
            clingo_set_error(clingo_result_bad_alloc, msg.data(), msg.size());
            return false;
        }
        added = true;
    }
    return PyClingo::create_python(script, data);
}
