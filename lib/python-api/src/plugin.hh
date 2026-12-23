#pragma once

#include <clingo/script.h>

#include <atomic>
#include <string_view>

#ifdef _WIN32
#define CLINGO_PLUGIN_EXPORT __declspec(dllexport)
#else
#define CLINGO_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

//! Prepare Python and get the script for executing Python code.
//!
//! The function must be called before the Python interpreter is initialized. The caller has to free the data with the
//! script's free callback.
extern "C" CLINGO_PLUGIN_EXPORT auto clingo_python_plugin(clingo_script_t *script, void **data) -> bool;

//! Run a function to register the script for executing Python code.
//!
//! Once the function succeeded, further calls fail.
template <class F> auto register_once(F const &fun) -> bool {
    static auto registered = std::atomic_flag{};
    if (registered.test_and_set()) {
        constexpr auto msg = std::string_view{"python scripts must be registered at most once"};
        clingo_set_error(clingo_result_logic, msg.data(), msg.size());
        return false;
    }
    if (!fun()) {
        registered.clear();
        return false;
    }
    return true;
}
