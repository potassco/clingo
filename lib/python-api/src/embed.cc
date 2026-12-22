#include "plugin.hh"

#include <embed.h>

extern "C" auto clingo_register_python(clingo_lib_t *lib) -> bool {
    auto script = clingo_script_t{};
    void *data = nullptr;
    return clingo_python_plugin(&script, &data) && clingo_script_register(lib, &script, data);
}
