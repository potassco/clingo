#include "core.hh"
#include "lib.hh"

#include <clingo/core/location.hh>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <mutex>
#include <span>
#include <vector>

using namespace CppClingo::CAPI;

extern "C" void clingo_version(int *major, int *minor, int *revision) {
    set_opt(major, CLINGO_VERSION_MAJOR);
    set_opt(minor, CLINGO_VERSION_MINOR);
    set_opt(revision, CLINGO_VERSION_REVISION);
}

extern "C" void clingo_result_string(clingo_result_t code, clingo_string_t *value) {
    auto str = [code]() -> std::string_view {
        switch (static_cast<clingo_result_e>(code)) {
            case clingo_result_success: {
                return "success";
            }
            case clingo_result_runtime: {
                return "runtime error";
            }
            case clingo_result_bad_alloc: {
                return "bad allocation";
            }
            case clingo_result_logic: {
                return "logic error";
            }
            case clingo_result_invalid: {
                return "invalid arguments";
            }
            case clingo_result_range: {
                return "range error";
            }
        }
        return "unknown error";
    }();
    value->data = str.data();
    value->size = str.size();
}

static_assert(static_cast<int>(CppClingo::MessageCode::trace) == clingo_message_trace);
static_assert(static_cast<int>(CppClingo::MessageCode::debug) == clingo_message_debug);
static_assert(static_cast<int>(CppClingo::MessageCode::info) == clingo_message_info);
static_assert(static_cast<int>(CppClingo::MessageCode::info_operation_undefined) == clingo_message_operation_undefined);
static_assert(static_cast<int>(CppClingo::MessageCode::info_atom_undefined) == clingo_message_atom_undefined);
static_assert(static_cast<int>(CppClingo::MessageCode::info_file_included) == clingo_message_file_included);
static_assert(static_cast<int>(CppClingo::MessageCode::info_global_variable) == clingo_message_global_variable);
static_assert(static_cast<int>(CppClingo::MessageCode::warn) == clingo_message_warn);
static_assert(static_cast<int>(CppClingo::MessageCode::error) == clingo_message_error);

extern "C" void clingo_message_string(clingo_message_t code, clingo_string_t *value) {
    auto str = [code]() -> std::string_view {
        switch (static_cast<clingo_message_e>(code)) {
            case clingo_message_trace: {
                return "trace";
            }
            case clingo_message_debug: {
                return "debug";
            }
            case clingo_message_info: {
                return "info";
            }
            case clingo_message_operation_undefined: {
                return "operation undefined";
            }
            case clingo_message_atom_undefined: {
                return "atom undefined";
            }
            case clingo_message_file_included: {
                return "file included";
            }
            case clingo_message_global_variable: {
                return "global variable";
            }
            case clingo_message_warn: {
                return "warning";
            }
            case clingo_message_error: {
                return "error";
            }
        }
        return "unknown message code";
    }();
    value->data = str.data();
    value->size = str.size();
}

extern "C" auto clingo_logger_new(clingo_logger_output_t output, void (*free)(void *data), void *data, size_t limit,
                                  clingo_logger_t **logger) -> bool {
    // NOTE: the user data is owned also if the function fails
    auto callbacks = LoggerCallbacks{output, free};
    auto own = CHandler<LoggerCallbacks>{&callbacks, data};
    CLINGO_TRY {
        require(logger != nullptr);
        *logger = std::make_unique<clingo_logger>(std::move(own), limit).release();
    }
    CLINGO_CATCH;
}

extern "C" void clingo_logger_acquire(clingo_logger_t *logger) {
    if (logger != nullptr) {
        logger->ref_count.fetch_add(1, std::memory_order_relaxed);
    }
}

extern "C" void clingo_logger_release(clingo_logger_t *logger) {
    if (logger != nullptr && logger->ref_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
        delete logger;
    }
}

extern "C" auto clingo_logger_check(clingo_logger_t *logger, clingo_message_t code) -> bool {
    return logger->log.check(to_message_code(code));
}

static auto cpp_notes(clingo_note_t const *notes, size_t size) -> std::vector<CppClingo::Note> {
    auto res = std::vector<CppClingo::Note>{};
    res.reserve(size);
    for (auto const &note : std::span{notes, size}) {
        res.emplace_back(std::string_view{note.message, note.size}, cpp_cast(note.location));
    }
    return res;
}

extern "C" void clingo_logger_print(clingo_logger_t *logger, clingo_message_t code, char const *message, size_t size,
                                    clingo_location_t const *location, clingo_note_t const *notes, size_t notes_size) {
    logger->log.print(to_message_code(code), {message, size}, cpp_cast(location), cpp_notes(notes, notes_size));
}

extern "C" void clingo_logger_log(clingo_logger_t *logger, clingo_message_t code, char const *message, size_t size,
                                  clingo_location_t const *location, clingo_note_t const *notes, size_t notes_size) {
    if (logger->log.check(to_message_code(code))) {
        clingo_logger_print(logger, code, message, size, location, notes, notes_size);
    }
}

extern "C" void clingo_logger_enable(clingo_logger_t *logger, clingo_message_t code, bool enable) {
    logger->log.enable(to_message_code(code), enable);
}

extern "C" auto clingo_logger_enabled(clingo_logger_t const *logger, clingo_message_t code) -> bool {
    return logger->log.enabled(to_message_code(code));
}

extern "C" void clingo_logger_set_limit(clingo_logger_t *logger, size_t limit) {
    logger->log.set_limit(limit);
}

extern "C" auto clingo_logger_get_limit(clingo_logger_t const *logger) -> size_t {
    return logger->log.limit();
}

extern "C" void clingo_logger_set_level(clingo_logger_t *logger, clingo_message_t level) {
    // NOTE: any message code is a valid level
    logger->log.set_level(static_cast<CppClingo::LogLevel>(to_message_code(level)));
}

extern "C" auto clingo_logger_get_level(clingo_logger_t const *logger) -> clingo_message_t {
    return static_cast<clingo_message_t>(logger->log.level());
}

extern "C" auto clingo_lib_new(clingo_lib_flags_t flags, clingo_lib_t **lib) -> bool {
    CLINGO_TRY {
        require(lib != nullptr);
        require((flags & ~(clingo_lib_flags_slotted | clingo_lib_flags_shared | clingo_lib_flags_fast_release)) == 0);
        *lib = std::make_unique<clingo_lib>(CppClingo::make_symbol_store((flags & clingo_lib_flags_slotted) != 0,
                                                                         (flags & clingo_lib_flags_shared) != 0),
                                            (flags & clingo_lib_flags_fast_release) != 0)
                   .release();
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_lib_set_owner(clingo_lib_t *lib, void const *tag, void *owner) -> bool {
    CLINGO_TRY {
        require(not_null(lib, tag));
        lib->owners.set(tag, owner);
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_lib_get_owner(clingo_lib_t const *lib, void const *tag) -> void * {
    return lib->owners.get(tag);
}

extern "C" auto clingo_lib_add_finalizer(clingo_lib_t *lib, clingo_finalizer_t finalizer, void *data) -> bool {
    CLINGO_TRY {
        require(not_null(lib, finalizer));
        lib->finalizers.emplace_back(finalizer, data);
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_lib_configure_collection(clingo_lib_t *lib, double factor, size_t minimum) -> bool {
    CLINGO_TRY {
        require(lib != nullptr && factor >= 0 && std::isfinite(factor));
        lib->store->gc_configure(factor, minimum);
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_lib_collect_symbols(clingo_lib_t *lib, bool *collected) -> bool {
    CLINGO_TRY {
        require(lib != nullptr);
        auto res = lib->store->gc(false).has_value();
        if (collected != nullptr) {
            *collected = res;
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_lib_get_serial(clingo_lib_t const *lib) -> uint64_t {
    return lib->serial;
}

extern "C" void clingo_lib_acquire(clingo_lib_t *lib) {
    if (lib != nullptr) {
        ++lib->ref_count;
    }
}

//! Run the finalizers and release the scripts.
static void release_resources(clingo_lib_t *lib) {
    while (!lib->finalizers.empty()) {
        auto [finalizer, data] = lib->finalizers.back();
        lib->finalizers.pop_back();
        finalizer(data);
    }
    lib->scripts = CppClingo::Control::Scripts{};
}

extern "C" void clingo_lib_release(clingo_lib_t *lib) {
    // NOTE: passing NULL only runs the cleanup of libraries kept for later
    if (lib != nullptr && --lib->ref_count > 0) {
        return;
    }
    if (lib != nullptr && lib->fast_release) {
        release_resources(lib);
        delete lib;
        return;
    }

    static std::mutex gc_mut;
    static auto *lst = static_cast<clingo_lib_t *>(nullptr);

    auto *pending = static_cast<clingo_lib_t *>(nullptr);
    {
        auto lck = std::unique_lock(gc_mut);
        pending = std::exchange(lst, nullptr);
    }

    auto *survivors = static_cast<clingo_lib_t *>(nullptr);
    auto collect_or_keep = [&](clingo_lib_t *item) {
        // NOTE: objects like ASTs hold static strings in their locations,
        // which the shutdown collection below deletes in bulk, so it must
        // not run while they exist
        if (item->objects.load(std::memory_order::acquire) > 0) {
            item->next_ = survivors;
            survivors = item;
            return;
        }
        // NOTE: if the store is still in use, the library is kept and
        // released again later; requesting a collection would only collect
        // garbage of a library that is about to be released anyway
        auto res = item->store->gc_try(true);
        if (!res.has_value() || get<0>(*res) > 0 || get<1>(*res) > 0) {
            item->next_ = survivors;
            survivors = item;
        } else {
            delete item;
        }
    };

    if (lib != nullptr) {
        release_resources(lib);
        collect_or_keep(lib);
    }

    while (pending != nullptr) {
        auto *nxt = pending->next_;
        collect_or_keep(pending);
        pending = nxt;
    }

    if (survivors != nullptr) {
        auto lck = std::unique_lock(gc_mut);
        auto **tail = &lst;
        while (*tail != nullptr) {
            tail = &(*tail)->next_;
        }
        *tail = survivors;
    }
#ifdef CLINGO_DEBUG
    {
        auto lck = std::unique_lock(gc_mut);
        if (lst != nullptr) {
            fprintf(stderr, "warning: libraries still in use are kept for later cleanup\n");
            fflush(stderr);
        }
    }
#endif
}

// definition of position

extern "C" auto clingo_string_builder_new(clingo_string_builder_t **bld) -> bool {
    CLINGO_TRY {
        require(bld != nullptr);
        // NOLINTNEXTLINE
        *bld = c_cast(new CppClingo::Util::OutputBuffer{});
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_string_builder_copy(clingo_string_builder_t const *src, clingo_string_builder_t **dst) -> bool {
    CLINGO_TRY {
        require(not_null(src, dst));
        auto oss = std::make_unique<CppClingo::Util::OutputBuffer>();
        *oss << cpp_cast(src)->view();
        *dst = c_cast(oss.release());
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_string_builder_append(clingo_string_builder_t *bld, char const *str, size_t n) -> bool {
    CLINGO_TRY {
        require(bld != nullptr && valid_span(str, n));
        *cpp_cast(bld) << std::string_view{str, n};
    }
    CLINGO_CATCH;
}

extern "C" void clingo_string_builder_free(clingo_string_builder_t const *bld) {
    // NOLINTNEXTLINE
    delete cpp_cast(bld);
}

extern "C" auto clingo_string_builder_string(clingo_string_builder_t const *bld, clingo_string_t *value) -> bool {
    CLINGO_TRY {
        require(not_null(bld, value));
        auto *cpp_bld = cpp_cast(const_cast<clingo_string_builder_t *>(bld)); // NOLINT
        value->data = cpp_bld->c_str();
        value->size = cpp_bld->size();
    }
    CLINGO_CATCH;
}

extern "C" void clingo_string_builder_clear(clingo_string_builder_t *bld) {
    cpp_cast(bld)->reset();
}

// definition of position

static auto c_cast(CppClingo::Position const *pos) -> clingo_position_t const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<clingo_position_t const *>(pos);
}

static auto cpp_cast(clingo_position_t const *pos) -> CppClingo::Position const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<CppClingo::Position const *>(pos);
}

//! Acquire a reference to the file name of a position handed out via the API.
//!
//! File names are static strings kept alive by the symbol store. Positions and
//! locations handed out via the API additionally hold a reference so that a
//! released library is not freed as long as they exist.
static auto acquire_file(CppClingo::Position const *pos) -> CppClingo::Position const * {
    pos->file().acquire();
    return pos;
}

//! Release the reference acquired with acquire_file().
static void release_file(CppClingo::Position const &pos) {
    pos.file().release();
}

extern "C" auto clingo_position_new(clingo_lib_t *lib, char const *file, size_t size, size_t line, size_t column,
                                    clingo_position_t const **pos) -> bool {
    CLINGO_TRY {
        require(not_null(lib, pos) && valid_span(file, size));
        // NOLINTNEXTLINE
        *pos = c_cast(acquire_file(
            new CppClingo::Position{lib->store->static_string(std::string_view{file, size}), line, column}));
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_position_copy(clingo_position_t const *src, clingo_position_t const **dst) -> bool {
    CLINGO_TRY {
        require(dst != nullptr);
        // NOLINTNEXTLINE
        *dst = src != nullptr ? c_cast(acquire_file(new CppClingo::Position{*cpp_cast(src)})) : nullptr;
    }
    CLINGO_CATCH;
}

extern "C" void clingo_position_free(clingo_position_t const *pos) {
    if (pos != nullptr) {
        release_file(*cpp_cast(pos));
        // NOLINTNEXTLINE
        delete cpp_cast(pos);
    }
}

extern "C" void clingo_position_file(clingo_position_t const *pos, clingo_string_t *value) {
    auto str = cpp_cast(pos)->file().view();
    value->data = str.data();
    value->size = str.size();
}

extern "C" auto clingo_position_line(clingo_position_t const *pos) -> size_t {
    return cpp_cast(pos)->line();
}

extern "C" auto clingo_position_column(clingo_position_t const *pos) -> size_t {
    return cpp_cast(pos)->column();
}

extern "C" auto clingo_position_hash(clingo_position_t const *pos) -> size_t {
    const auto *p = cpp_cast(pos);
    return CppClingo::Util::value_hash_combine(p->file(), p->line(), p->column());
}

extern "C" auto clingo_position_equal(clingo_position_t const *a, clingo_position_t const *b) -> bool {
    return *cpp_cast(a) == *cpp_cast(b);
}

extern "C" auto clingo_position_compare(clingo_position_t const *a, clingo_position_t const *b) -> int {
    return c_cast(*cpp_cast(a) <=> *cpp_cast(b));
}

extern "C" auto clingo_position_to_string(clingo_position_t const *pos, clingo_string_builder_t *str) -> bool {
    CLINGO_TRY {
        require(not_null(pos, str));
        *cpp_cast(str) << *cpp_cast(pos);
    }
    CLINGO_CATCH;
}

// definition of location

//! Acquire references to the file names of a location handed out via the API.
static auto acquire_files(CppClingo::Location const *loc) -> CppClingo::Location const * {
    acquire_file(&loc->begin());
    acquire_file(&loc->end());
    return loc;
}

extern "C" auto clingo_location_new(clingo_position_t const *begin, clingo_position_t const *end,
                                    clingo_location_t const **loc) -> bool {
    CLINGO_TRY {
        require(not_null(begin, end, loc));
        // NOLINTNEXTLINE
        *loc = c_cast(acquire_files(new CppClingo::Location{*cpp_cast(begin), *cpp_cast(end)}));
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_location_copy(clingo_location_t const *src, clingo_location_t const **dst) -> bool {
    CLINGO_TRY {
        require(dst != nullptr);
        // NOLINTNEXTLINE
        *dst = src != nullptr ? c_cast(acquire_files(new CppClingo::Location{*cpp_cast(src)})) : nullptr;
    }
    CLINGO_CATCH;
}

extern "C" void clingo_location_free(clingo_location_t const *loc) {
    if (loc != nullptr) {
        release_file(cpp_cast(loc)->begin());
        release_file(cpp_cast(loc)->end());
        // NOLINTNEXTLINE
        delete cpp_cast(loc);
    }
}

extern "C" auto clingo_location_begin(clingo_location_t const *loc) -> clingo_position_t const * {
    return c_cast(&cpp_cast(loc)->begin());
}

extern "C" auto clingo_location_end(clingo_location_t const *loc) -> clingo_position_t const * {
    return c_cast(&cpp_cast(loc)->end());
}

extern "C" auto clingo_location_hash(clingo_location_t const *loc) -> size_t {
    auto const *l = cpp_cast(loc);
    return CppClingo::Util::value_hash_combine(clingo_position_hash(c_cast(&l->begin())),
                                               clingo_position_hash(c_cast(&l->end())));
}

extern "C" auto clingo_location_equal(clingo_location_t const *a, clingo_location_t const *b) -> bool {
    return *cpp_cast(a) == *cpp_cast(b);
}

extern "C" auto clingo_location_compare(clingo_location_t const *a, clingo_location_t const *b) -> int {
    return c_cast(*cpp_cast(a) <=> *cpp_cast(b));
}

extern "C" auto clingo_location_to_string(clingo_location_t const *loc, clingo_string_builder_t *str) -> bool {
    CLINGO_TRY {
        require(not_null(loc, str));
        *cpp_cast(str) << *cpp_cast(loc);
    }
    CLINGO_CATCH;
}
