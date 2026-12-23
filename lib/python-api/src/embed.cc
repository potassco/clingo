#include "plugin.hh"

#include <clingo/python.h>

extern "C" auto clingo_register_python(clingo_lib_t *lib) -> bool {
    return register_once([lib] {
        auto script = clingo_script_t{};
        void *data = nullptr;
        return clingo_python_plugin(&script, &data) && clingo_script_register(lib, &script, data);
    });
}
