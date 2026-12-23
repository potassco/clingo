//! Python scripting support that loads Python on demand.
//!
//! Applications do not depend on Python when this file is used.
//! Instead, the Python library and a plugin with the bindings are loaded when
//! the first script is executed. The bindings use the stable ABI of Python,
//! so the same application works with different Python versions.

#include "plugin.hh"

#include <clingo/python.h>
#include <clingo/script.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#ifdef __APPLE__
#include <cstdint>
#include <mach-o/dyld.h>
#endif

namespace {

namespace fs = std::filesystem;

//! The oldest minor version of Python 3 supporting the used stable ABI.
constexpr auto min_minor = 11;

//! An object to determine the library containing this code.
constexpr auto anchor = char{0};

// platform specific functions

#ifdef _WIN32

using Handle = HMODULE;

auto last_error() -> std::string {
    return std::system_category().message(static_cast<int>(GetLastError()));
}

auto open_library(fs::path const &path, [[maybe_unused]] bool global) -> Handle {
    // NOTE: also search the directory of the library for its dependencies
    return LoadLibraryExW(path.c_str(), nullptr, path.is_absolute() ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
}

auto find_function(Handle handle, char const *name) -> void * {
    return reinterpret_cast<void *>(GetProcAddress(handle, name));
}

//! Get the directory containing this library.
auto library_dir() -> fs::path {
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&anchor), &module) == 0) {
        return {};
    }
    auto name = std::wstring(MAX_PATH, L'\0');
    while (true) {
        auto size = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
        if (size == 0) {
            return {};
        }
        if (size < name.size()) {
            name.resize(size);
            return fs::path{name}.parent_path();
        }
        name.resize(2 * name.size());
    }
}

#else

using Handle = void *;

auto last_error() -> std::string {
    auto const *msg = dlerror(); // NOLINT(concurrency-mt-unsafe)
    return msg != nullptr ? msg : "unknown error";
}

auto open_library(fs::path const &path, bool global) -> Handle {
    return dlopen(path.c_str(), RTLD_NOW | (global ? RTLD_GLOBAL : RTLD_LOCAL));
}

auto find_function(Handle handle, char const *name) -> void * {
    return dlsym(handle, name);
}

#ifdef __APPLE__

//! Get the path of the running application.
auto application_path() -> fs::path {
    auto size = uint32_t{0};
    _NSGetExecutablePath(nullptr, &size);
    auto name = std::string(size, 0);
    if (_NSGetExecutablePath(name.data(), &size) != 0) {
        return {};
    }
    return name.c_str();
}

#endif

//! Get the directory containing this library.
auto library_dir() -> fs::path {
#ifdef __APPLE__
    // NOTE: The path reported for a loaded library is not reliable because
    // macOS determines it from the opened file. If there are hard links to the
    // file, this can be the path of another link. For example, conda links the
    // files of a package into all environments. Hence, the library is searched
    // relative to the application first. Applications that are not installed
    // next to the library have to rely on the reported path.
    auto ec = std::error_code{};
    auto app = application_path();
    for (auto const &path : {app, fs::canonical(app, ec)}) {
        for (auto const &dir : {path.parent_path(), path.parent_path().parent_path() / "lib"}) {
            if (!path.empty() && fs::exists(dir / CLINGO_PYTHON_PLUGIN, ec)) {
                return dir;
            }
        }
    }
#endif
    auto info = Dl_info{};
    if (dladdr(&anchor, &info) == 0 || info.dli_fname == nullptr) {
        return {};
    }
    auto path = fs::path{info.dli_fname};
    auto dir = path.parent_path();
    // NOTE: the plugin is not necessarily linked together with the library
    auto err = std::error_code{};
    if (!fs::exists(dir / CLINGO_PYTHON_PLUGIN, err)) {
        if (auto real = fs::canonical(path, err).parent_path(); fs::exists(real / CLINGO_PYTHON_PLUGIN, err)) {
            return real;
        }
    }
    return dir;
}

#endif

//! Get the minor version of a Python 3 library given its file name.
//!
//! Returns -1 if the name does not belong to a (GIL-enabled) Python library.
auto python_minor(std::string_view name) -> int {
#ifdef _WIN32
    constexpr auto prefix = std::string_view{"python3"};
    constexpr auto suffix = std::string_view{".dll"};
#elif defined(__APPLE__)
    constexpr auto prefix = std::string_view{"libpython3."};
    constexpr auto suffix = std::string_view{".dylib"};
#else
    constexpr auto prefix = std::string_view{"libpython3."};
    constexpr auto suffix = std::string_view{".so.1.0"};
#endif
    if (!name.starts_with(prefix) || !name.ends_with(suffix) || name.size() <= prefix.size() + suffix.size()) {
        return -1;
    }
    name.remove_prefix(prefix.size());
    name.remove_suffix(suffix.size());
    auto minor = 0;
    auto const *end = name.data() + name.size(); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    auto [ptr, ec] = std::from_chars(name.data(), end, minor);
    return ec == std::errc{} && ptr == end ? minor : -1;
}

//! Check if the standard library belonging to a Python library is installed.
//!
//! Python terminates the process if it cannot find its standard library.
auto has_stdlib(fs::path const &dir, [[maybe_unused]] int minor) -> bool {
    auto ec = std::error_code{};
#ifdef _WIN32
    return fs::exists(dir / "Lib" / "os.py", ec);
#else
    // NOTE: on multiarch systems, the library is in a subdirectory
    auto name = "python3." + std::to_string(minor);
    return fs::exists(dir / name / "os.py", ec) || fs::exists(dir.parent_path() / name / "os.py", ec);
#endif
}

//! Find the usable Python libraries in the given directory starting with the newest.
auto find_python(fs::path const &dir) -> std::vector<fs::path> {
    auto found = std::vector<std::pair<int, fs::path>>{};
    auto ec = std::error_code{};
    for (auto it = fs::directory_iterator{dir, ec}; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
        if (auto minor = python_minor(it->path().filename().string()); minor >= min_minor && has_stdlib(dir, minor)) {
            found.emplace_back(minor, it->path());
        }
    }
    std::ranges::sort(found, std::greater{});
    auto res = std::vector<fs::path>{};
    for (auto &[minor, path] : found) {
        res.emplace_back(std::move(path));
    }
    return res;
}

//! Load the Python library and return its path.
//!
//! The library can be selected with an environment variable. Otherwise, the
//! libraries installed next to clingo are tried and, if there are none, the
//! system is searched for the version clingo was built with.
auto load_python(fs::path const &dir, std::string &error) -> fs::path {
    auto paths = std::vector<fs::path>{};
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    auto const *selected = std::getenv("CLINGO_PYTHON_LIBRARY");
    if (selected != nullptr && *selected != '\0') {
        paths.emplace_back(selected);
    } else {
        paths = find_python(dir);
#ifdef _WIN32
        // NOTE: conda installs Python into the root of an environment and other
        // libraries into Library/bin
        if (paths.empty()) {
            paths = find_python(dir.parent_path().parent_path());
        }
#endif
        paths.emplace_back(CLINGO_PYTHON_LIBRARY);
    }
    for (auto &path : paths) {
        // NOTE: Windows requires backslashes
        path.make_preferred();
        if (open_library(path, true) != nullptr) {
            return path;
        }
        error += "\n  " + path.string() + ": " + last_error();
    }
    error = "loading the python library failed (it can be selected with CLINGO_PYTHON_LIBRARY):" + error;
    return {};
}

//! The script handed to clingo, which forwards to the script in the plugin.
struct Loader {
    clingo_script_t script{};
    void *data{nullptr};
    std::string error;
    bool tried{false};
    bool loaded{false};
};

//! Load Python and the plugin, storing an error message on failure.
void load_plugin(Loader &loader) {
    auto dir = library_dir();
    auto python = load_python(dir, loader.error);
    if (python.empty()) {
        return;
    }
    loader.error.clear();
    auto path = dir / CLINGO_PYTHON_PLUGIN;
    if (auto ec = std::error_code{}; !fs::exists(path, ec)) {
        loader.error = "the python plugin of clingo is not installed: " + path.string();
        return;
    }
#ifdef _WIN32
    // NOTE: the plugin depends on the library with the stable ABI, which is not
    // necessarily in the search path
    if (python.is_absolute()) {
        open_library(python.parent_path() / "python3.dll", true);
    }
#endif
    auto *plugin = open_library(path, false);
    if (plugin == nullptr) {
        loader.error = "loading the python plugin failed: " + path.string() + ": " + last_error();
        return;
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    auto init = reinterpret_cast<decltype(&clingo_python_plugin)>(find_function(plugin, "clingo_python_plugin"));
    if (init == nullptr) {
        loader.error = "loading the python plugin failed: " + last_error();
        return;
    }
    if (!init(&loader.script, &loader.data)) {
        auto code = clingo_result_t{};
        auto msg = clingo_string_t{};
        clingo_get_error(&code, &msg);
        loader.error = std::string{msg.data, msg.size};
        return;
    }
    loader.loaded = true;
}

//! Ensure that the plugin is loaded, trying to load it only once.
auto load(Loader &loader) -> bool {
    if (!std::exchange(loader.tried, true)) {
        try {
            load_plugin(loader);
        } catch (std::exception const &e) {
            loader.error = e.what();
        }
    }
    if (!loader.loaded) {
        clingo_set_error(clingo_result_runtime, loader.error.data(), loader.error.size());
    }
    return loader.loaded;
}

auto cast(void *data) -> Loader & {
    return *static_cast<Loader *>(data);
}

// callbacks forwarding to the plugin

auto load_execute(char const *code, size_t size, void *data) -> bool {
    auto &loader = cast(data);
    return load(loader) && loader.script.execute(code, size, loader.data);
}

auto load_call(clingo_lib_t *lib, clingo_location_t const *loc, char const *name, size_t name_size,
               clingo_symbol_t const *arguments, size_t arguments_size, clingo_symbol_callback_t cb, void *cb_data,
               void *data) -> bool {
    auto &loader = cast(data);
    return load(loader) &&
           loader.script.call(lib, loc, name, name_size, arguments, arguments_size, cb, cb_data, loader.data);
}

auto load_callable(char const *name, size_t size, size_t arguments, bool *result, void *data) -> bool {
    // NOTE: there are no functions as long as no script has been executed
    auto &loader = cast(data);
    if (!loader.loaded) {
        *result = false;
        return true;
    }
    return loader.script.callable(name, size, arguments, result, loader.data);
}

auto load_main(clingo_lib_t *lib, clingo_control_t *control, void *data) -> bool {
    auto &loader = cast(data);
    return !loader.loaded || loader.script.main(lib, control, loader.data);
}

void load_name([[maybe_unused]] void *data, clingo_string_t *name) {
    constexpr auto view = std::string_view{"python"};
    *name = clingo_string_t{view.data(), view.size()};
}

void load_version(void *data, clingo_string_t *version) {
    auto &loader = cast(data);
    if (load(loader)) {
        loader.script.version(loader.data, version);
        return;
    }
    clingo_clear_error();
    constexpr auto view = std::string_view{"not found"};
    *version = clingo_string_t{view.data(), view.size()};
}

void load_free(void *data) {
    auto *loader = &cast(data);
    if (loader->loaded) {
        loader->script.free(loader->data);
    }
    delete loader; // NOLINT(cppcoreguidelines-owning-memory)
}

constexpr auto load_script = clingo_script_t{
    load_execute, load_call, load_callable, load_main, load_name, load_version, load_free,
};

} // namespace

extern "C" auto clingo_register_python(clingo_lib_t *lib) -> bool {
    return register_once([lib] {
        auto *loader = new (std::nothrow) Loader{}; // NOLINT(cppcoreguidelines-owning-memory)
        if (loader == nullptr) {
            constexpr auto msg = std::string_view{"out of memory"};
            clingo_set_error(clingo_result_bad_alloc, msg.data(), msg.size());
            return false;
        }
        return clingo_script_register(lib, &load_script, loader);
    });
}
