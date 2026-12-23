// Test that applications can add support for Python scripts.
//
// The given arguments are passed to the clingo main function.

#include <clingo/app.h>
#include <clingo/python.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { max_args = 8 };

int main(int argc, char *argv[]) {
    int code = EXIT_FAILURE;
    clingo_lib_t *lib = NULL;
    clingo_string_t args[max_args];
    size_t size = 0;
    for (int i = 1; i < argc && size < max_args; ++i, ++size) {
        args[size].data = argv[i];
        args[size].size = strlen(argv[i]);
    }
    if (!clingo_lib_new(clingo_lib_flags_slotted, &lib)) {
        return EXIT_FAILURE;
    }
    // a failed call must not prevent later ones from succeeding
    if (clingo_register_python(NULL)) {
        fputs("registering python without a library succeeded\n", stderr);
        goto out;
    }
    if (!clingo_register_python(lib)) {
        fputs("registering python failed\n", stderr);
        goto out;
    }
    // registering a second time has to fail without side effects
    clingo_result_t result = clingo_result_success;
    clingo_string_t message;
    if (clingo_register_python(lib)) {
        fputs("registering python twice succeeded\n", stderr);
        goto out;
    }
    clingo_get_error(&result, &message);
    if (result != clingo_result_logic) {
        fputs("registering python twice failed with an unexpected error\n", stderr);
        goto out;
    }
    if (!clingo_main(lib, args, size, NULL, NULL, NULL, &code)) {
        code = EXIT_FAILURE;
    }
out:
    clingo_lib_release(lib);
    return code;
}
