#pragma once

#include <clingo/core.h>
#include <clingo/symbol.h>

#include <clingo/control/script.hh>
#include <clingo/core/backend.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/symbol.hh>

#include <potassco/basic_types.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <source_location>
#include <span>
#include <stdexcept> // IWYU pragma: keep
#include <type_traits>
#include <utility>
#include <vector>

namespace CppClingo::CAPI {

//! Borrowed pointers to objects of language bindings identified by tags.
//!
//! Language bindings can use this to map C objects back to their wrappers.
class Owners {
  public:
    //! Set (owner != nullptr) or remove (owner == nullptr) the owner with the given tag.
    void set(void const *tag, void *owner) {
        auto it = std::ranges::find(owners_, tag, &Entry::first);
        if (it == owners_.end()) {
            if (owner != nullptr) {
                owners_.emplace_back(tag, owner);
            }
        } else if (owner != nullptr) {
            it->second = owner;
        } else {
            owners_.erase(it);
        }
    }
    //! Get the owner with the given tag or nullptr.
    [[nodiscard]] auto get(void const *tag) const -> void * {
        auto it = std::ranges::find(owners_, tag, &Entry::first);
        return it != owners_.end() ? it->second : nullptr;
    }

  private:
    using Entry = std::pair<void const *, void *>;

    std::vector<Entry> owners_;
};

//! Get a new serial number for a library (see clingo_lib_get_serial).
inline auto next_lib_serial() -> uint64_t {
    static auto serial = std::atomic<uint64_t>{0};
    return serial.fetch_add(1, std::memory_order::relaxed) + 1;
}

} // namespace CppClingo::CAPI

struct clingo_lib {
    clingo_lib(std::unique_ptr<CppClingo::SymbolStore> store, bool fast_release)
        : store{std::move(store)}, fast_release{fast_release} {}
    //! The unique serial number of the library.
    uint64_t serial = CppClingo::CAPI::next_lib_serial();
    std::unique_ptr<CppClingo::SymbolStore> store;
    CppClingo::Control::Scripts scripts;
    CppClingo::CAPI::Owners owners;
    std::vector<std::pair<clingo_finalizer_t, void *>> finalizers;
    clingo_lib_t *next_ = nullptr;
    std::atomic<size_t> ref_count = 1;
    //! The number of objects handed out via the API that refer to the
    //! library without holding a reference, like ASTs.
    //!
    //! A released library is only freed once this number is zero.
    std::atomic<size_t> objects = 0;
    bool fast_release;
};

namespace CppClingo::CAPI {

//! Import a symbol into the given store.
//!
//! The resulting symbol is equal to the given one but stored in the given
//! store. It is not referenced, so garbage collection has to be blocked until
//! a reference is acquired.
auto import_symbol_ref(SymbolStore &store, Symbol sym) -> Symbol;

//! Helper to manage C handlers with userdata.
//!
//! The handlers are expected to have a `free` function pointer to cleanup the
//! userdata.
template <class Handler> class CHandler {
  public:
    CHandler(Handler const *handler, void *data) noexcept
        : handler_{handler != nullptr ? std::optional{*handler} : std::nullopt}, data_{data} {}

    ~CHandler() { cleanup(); }

    CHandler(const CHandler &other) = delete;
    auto operator=(const CHandler &other) -> CHandler & = delete;

    CHandler(CHandler &&other) noexcept
        : handler_{std::exchange(other.handler_, std::nullopt)}, data_{std::exchange(other.data_, nullptr)} {}
    auto operator=(CHandler &&other) noexcept -> CHandler & {
        if (this != &other) {
            cleanup();
            handler_ = std::exchange(other.handler_, std::nullopt);
            data_ = std::exchange(other.data_, nullptr);
        }
        return *this;
    }

    auto operator->() -> Handler * { return handler(); }
    explicit operator bool() const noexcept { return handler_.has_value(); }

    auto handler() -> Handler * { return handler_ ? &*handler_ : nullptr; }
    auto data() -> void * { return data_; }
    //! Give up ownership of the user data without freeing it.
    void release() noexcept { handler_.reset(); }

  private:
    void cleanup() noexcept {
        if (handler_ && handler_->free) {
            handler_->free(data_);
        }
    }

    std::optional<Handler> handler_;
    void *data_;
};

static constexpr auto c_cast(std::strong_ordering cmp) noexcept -> int {
    // NOLINTNEXTLINE(readability-avoid-nested-conditional-operator)
    return (cmp < 0) ? -1 : ((cmp == 0) ? 0 : 1);
}

inline auto c_cast(CppClingo::Location const *loc) -> clingo_location_t const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<clingo_location_t const *>(loc);
}

// NOTE: notes have the same members in the same order in both APIs
static_assert(std::is_standard_layout_v<CppClingo::Note> && std::is_standard_layout_v<clingo_note_t> &&
              sizeof(CppClingo::Note) == sizeof(clingo_note_t) && alignof(CppClingo::Note) == alignof(clingo_note_t));

//! Cast a C note array to its C++ representation.
inline auto cpp_cast(clingo_note_t const *notes) -> CppClingo::Note const * {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<CppClingo::Note const *>(notes);
}

//! Cast a C++ note array to its C representation.
inline auto c_cast(CppClingo::Note const *notes) -> clingo_note_t const * {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<clingo_note_t const *>(notes);
}

inline auto cpp_cast(clingo_location const *loc) -> CppClingo::Location const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<CppClingo::Location const *>(loc);
}

//! Convert a C++ message to its C representation.
inline auto c_message(CppClingo::Message const &msg) -> clingo_message_t {
    return {
        static_cast<clingo_message_code_t>(msg.code),
        msg.text.data(),
        msg.text.size(),
        c_cast(msg.loc),
        c_cast(msg.notes.data()),
        msg.notes.size(),
    };
}

inline auto c_cast(CppClingo::Symbol const *sym) -> clingo_symbol_t const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<clingo_symbol_t const *>(sym);
}

inline auto c_cast(CppClingo::SharedSymbol const *sym) -> clingo_symbol_t const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<clingo_symbol_t const *>(sym);
}

inline auto cpp_cast(clingo_symbol_t sym) -> CppClingo::Symbol {
    return CppClingo::Symbol::from_rep(sym);
}

inline auto cpp_cast(clingo_symbol_t const *sym) -> CppClingo::Symbol const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<CppClingo::Symbol const *>(sym);
}

inline auto map(clingo_weighted_literal_t const *lits, size_t size) -> Potassco::WeightLitSpan {
    // NOLINTNEXTLINE
    return Potassco::WeightLitSpan{reinterpret_cast<Potassco::WeightLit const *>(lits), size};
}

inline auto map(Potassco::WeightLitSpan lits) -> clingo_weighted_literal_t const * {
    // NOLINTNEXTLINE
    return reinterpret_cast<clingo_weighted_literal_t const *>(lits.data());
}

void raise_error();
auto store_error() -> bool;
auto fail_with(clingo_result_t code, std::string_view msg) -> bool;

// Argument checks
//
// The checks are meant for functions that can fail and run within
// CLINGO_TRY/CLINGO_CATCH. Failed checks throw an exception that is reported
// as clingo_result_invalid (or clingo_result_range for indices) naming the
// calling function.

//! Throw an exception reporting invalid arguments of the function at the given location.
[[noreturn, gnu::cold, gnu::noinline]] void fail_invalid(std::source_location loc);

//! Throw an exception reporting an index out of range of the function at the given location.
[[noreturn, gnu::cold, gnu::noinline]] void fail_range(std::source_location loc);

//! Check the arguments of a C API function.
inline void require(bool cond, std::source_location loc = std::source_location::current()) {
    if (!cond) [[unlikely]] {
        fail_invalid(loc);
    }
}

//! Check that the given value is a valid atom.
inline auto valid_atom(clingo_atom_t atom) -> bool {
    return atom > 0 && atom <= static_cast<clingo_atom_t>(prg_lit_max);
}

//! Check that the given value is a valid literal.
inline auto valid_lit(clingo_literal_t lit) -> bool {
    return lit != 0 && lit >= prg_lit_min;
}

//! Convert a C message code treating unknown codes as errors.
inline auto to_message_code(clingo_message_code_t code) noexcept -> MessageCode {
    if (code < clingo_message_code_trace || code > clingo_message_code_error) {
        return MessageCode::error;
    }
    return static_cast<MessageCode>(code);
}

//! The output callback of a C logger together with the function to free its data.
struct LoggerCallbacks {
    clingo_logger_output_t output; //!< the output callback (may be NULL)
    void (*free)(void *data);      //!< the function to free the user data (may be NULL)
};

} // namespace CppClingo::CAPI

struct clingo_logger {
    //! Create a logger without callbacks.
    explicit clingo_logger(size_t limit) : callbacks{nullptr, nullptr}, log{nullptr, limit} {}
    //! Create a logger taking ownership of the user data of the given callbacks.
    clingo_logger(CppClingo::CAPI::CHandler<CppClingo::CAPI::LoggerCallbacks> callbacks, size_t limit)
        : callbacks{std::move(callbacks)}, log{make_output(this->callbacks), limit} {}

    //! The callbacks, which outlive the logger using them.
    CppClingo::CAPI::CHandler<CppClingo::CAPI::LoggerCallbacks> callbacks;
    CppClingo::Logger log;
    std::atomic<size_t> ref_count = 1;

  private:
    static auto make_output(CppClingo::CAPI::CHandler<CppClingo::CAPI::LoggerCallbacks> &callbacks)
        -> CppClingo::Logger::Output {
        if (!callbacks || callbacks->output == nullptr) {
            return nullptr;
        }
        return [output = callbacks->output, data = callbacks.data()](CppClingo::Message const &msg) {
            auto c_msg = CppClingo::CAPI::c_message(msg);
            output(&c_msg, data);
        };
    }
};

namespace CppClingo::CAPI {

//! A counted reference to a C logger.
//!
//! Dereferencing gives the logger used by clingo.
class LoggerRef {
  public:
    //! Acquire a reference to the given logger or create a default logger.
    explicit LoggerRef(clingo_logger_t *logger) : ptr_{acquire(logger)} {}

    //! Get the logger used by clingo.
    auto operator*() const noexcept -> Logger & { return ptr_->log; }
    //! Get the logger used by clingo.
    auto operator->() const noexcept -> Logger * { return &ptr_->log; }
    //! Get the C logger.
    [[nodiscard]] auto get() const noexcept -> clingo_logger_t * { return ptr_.get(); }

  private:
    struct Release {
        void operator()(clingo_logger_t *logger) const noexcept { clingo_logger_release(logger); }
    };

    static auto acquire(clingo_logger_t *logger) -> clingo_logger_t * {
        if (logger == nullptr) {
            return std::make_unique<clingo_logger>(default_message_limit).release();
        }
        clingo_logger_acquire(logger);
        return logger;
    }

    std::unique_ptr<clingo_logger_t, Release> ptr_;
};

//! Check that an index passed to a C API function is in range.
inline void require_index(bool cond, std::source_location loc = std::source_location::current()) {
    if (!cond) [[unlikely]] {
        fail_range(loc);
    }
}

//! Check whether none of the given pointers is null.
template <class... T>
    requires(std::is_pointer_v<T> && ...)
constexpr auto not_null(T... ptrs) noexcept -> bool {
    return ((ptrs != nullptr) && ...);
}

//! Check whether a pointer is valid for an array of the given size.
template <class T> constexpr auto valid_span(T const *ptr, size_t size) noexcept -> bool {
    return ptr != nullptr || size == 0;
}

//! Check whether an array of strings and the strings in it are valid.
constexpr auto valid_strings(clingo_string_t const *strs, size_t size) noexcept -> bool {
    return valid_span(strs, size) &&
           std::ranges::all_of(std::span{strs, size}, [](auto const &x) { return valid_span(x.data, x.size); });
}

//! Write an optional out parameter if it is not null.
template <class T, class U> constexpr void set_opt(T *out, U &&value) {
    if (out != nullptr) {
        *out = std::forward<U>(value);
    }
}

inline void handle_error(bool res) {
    if (!res) {
        raise_error();
    }
}

inline void handle_error_no_code(bool res);

template <typename In, typename C, typename Pred> auto append_n(In begin, size_t n, C &out, Pred pred) {
    out.reserve(out.size() + n);
    for (auto end = begin + n; begin != end; ++begin) {
        out.emplace_back(pred(*begin));
    }
}

// NOLINTBEGIN(cppcoreguidelines-macro-usage)

#define CLINGO_TRY try
#define CLINGO_CATCH                                                                                                   \
    catch (...) {                                                                                                      \
        return store_error();                                                                                          \
    }                                                                                                                  \
    return true

// NOLINTEND(cppcoreguidelines-macro-usage)

} // namespace CppClingo::CAPI
