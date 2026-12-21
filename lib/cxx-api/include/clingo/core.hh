#pragma once

#include <clingo/core.h>
#include <clingo/shared.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <exception>
#include <functional>
#include <iterator>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Clingo {

namespace Detail {

template <typename> inline constexpr bool always_false = false;

// NOLINTBEGIN

#ifndef __clang_analyzer__
#define CLINGO_ENABLE_BITSET_ENUM(E, ...)                                                                              \
    [[nodiscard]] CLINGO_ENUM_OP(~, (E a), __VA_ARGS__)->E {                                                           \
        return static_cast<E>(~static_cast<std::underlying_type_t<E>>(a));                                             \
    }                                                                                                                  \
    [[nodiscard]] CLINGO_ENUM_OP(|, (E a, E b), __VA_ARGS__)->E {                                                      \
        return static_cast<E>(static_cast<std::underlying_type_t<E>>(a) | static_cast<std::underlying_type_t<E>>(b));  \
    }                                                                                                                  \
    CLINGO_ENUM_OP(|=, (E & a, E b), __VA_ARGS__)->E & {                                                               \
        return a = a | b;                                                                                              \
    }                                                                                                                  \
    [[nodiscard]] CLINGO_ENUM_OP(&, (E a, E b), __VA_ARGS__)->E {                                                      \
        return static_cast<E>(static_cast<std::underlying_type_t<E>>(a) & static_cast<std::underlying_type_t<E>>(b));  \
    }                                                                                                                  \
    CLINGO_ENUM_OP(&=, (E & a, E b), __VA_ARGS__)->E & {                                                               \
        return a = a & b;                                                                                              \
    }                                                                                                                  \
    [[nodiscard]] CLINGO_ENUM_OP(-, (E a, E b), __VA_ARGS__)->E {                                                      \
        return static_cast<E>(static_cast<std::underlying_type_t<E>>(a) & static_cast<std::underlying_type_t<E>>(~b)); \
    }                                                                                                                  \
    CLINGO_ENUM_OP(-=, (E & a, E b), __VA_ARGS__)->E & {                                                               \
        return a = a - b;                                                                                              \
    }                                                                                                                  \
    [[nodiscard]] CLINGO_ENUM_OP(^, (E a, E b), __VA_ARGS__)->E {                                                      \
        return static_cast<E>(static_cast<std::underlying_type_t<E>>(a) ^ static_cast<std::underlying_type_t<E>>(b));  \
    }                                                                                                                  \
    CLINGO_ENUM_OP(^=, (E & a, E b), __VA_ARGS__)->E & {                                                               \
        return a = a ^ b;                                                                                              \
    }                                                                                                                  \
    [[nodiscard]] [[maybe_unused]] inline __VA_ARGS__ constexpr auto intersects(E a, E b) -> bool {                    \
        return static_cast<std::underlying_type_t<E>>(a & b) != 0;                                                     \
    }                                                                                                                  \
    static_assert(std::is_enum_v<E>)
#define CLINGO_ENUM_OP(op, arg, ...) [[maybe_unused]] inline __VA_ARGS__ constexpr auto operator op arg noexcept
#else
#define CLINGO_ENABLE_BITSET_ENUM(E, ...)                                                                              \
    [[nodiscard]] CLINGO_ENUM_OP(~, (E a), __VA_ARGS__)->E;                                                            \
    [[nodiscard]] CLINGO_ENUM_OP(|, (E a, E b), __VA_ARGS__)->E;                                                       \
    CLINGO_ENUM_OP(|=, (E & a, E b), __VA_ARGS__)->E &;                                                                \
    [[nodiscard]] CLINGO_ENUM_OP(&, (E a, E b), __VA_ARGS__)->E;                                                       \
    CLINGO_ENUM_OP(&=, (E & a, E b), __VA_ARGS__)->E &;                                                                \
    [[nodiscard]] CLINGO_ENUM_OP(-, (E a, E b), __VA_ARGS__)->E;                                                       \
    CLINGO_ENUM_OP(-=, (E & a, E b), __VA_ARGS__)->E &;                                                                \
    [[nodiscard]] CLINGO_ENUM_OP(^, (E a, E b), __VA_ARGS__)->E;                                                       \
    CLINGO_ENUM_OP(^=, (E & a, E b), __VA_ARGS__)->E &;                                                                \
    [[nodiscard]] [[maybe_unused]] __VA_ARGS__ auto intersects(E a, E b) -> bool;                                      \
    static_assert(std::is_enum_v<E>)
#define CLINGO_ENUM_OP(op, arg, ...) [[maybe_unused]] __VA_ARGS__ auto operator op arg noexcept
#endif

// NOLINTEND

#define CLINGO_TRY try
#define CLINGO_CATCH                                                                                                   \
    catch (...) {                                                                                                      \
        return Clingo::Detail::store_error();                                                                          \
    }                                                                                                                  \
    return true

//! Store the active exception as a clingo error.
inline auto store_error() -> bool {
    try {
        throw;
    } catch (std::out_of_range const &e) {
        auto msg = std::string_view{e.what()};
        return clingo_set_error(clingo_result_range, msg.data(), msg.size());
    } catch (std::invalid_argument const &e) {
        auto msg = std::string_view{e.what()};
        return clingo_set_error(clingo_result_invalid, msg.data(), msg.size());
    } catch (std::bad_alloc const &e) {
        auto msg = std::string_view{e.what()};
        return clingo_set_error(clingo_result_bad_alloc, msg.data(), msg.size());
    } catch (std::logic_error const &e) {
        auto msg = std::string_view{e.what()};
        return clingo_set_error(clingo_result_logic, msg.data(), msg.size());
    } catch (std::exception const &e) {
        auto msg = std::string_view{e.what()};
        return clingo_set_error(clingo_result_runtime, msg.data(), msg.size());
    } catch (...) {
        auto msg = std::string_view{"no message"};
        return clingo_set_error(clingo_result_runtime, msg.data(), msg.size());
    }
}

//! Raise the current clingo error as an exception.
inline void raise_error() {
    clingo_string_t str;
    clingo_result_t rc = clingo_result_success;
    clingo_get_error(&rc, &str);
    switch (rc) {
        case clingo_result_bad_alloc: {
            throw std::bad_alloc{};
        }
        case clingo_result_logic: {
            throw std::logic_error{std::string{str.data, str.size}};
        }
        case clingo_result_invalid: {
            throw std::invalid_argument{std::string{str.data, str.size}};
        }
        case clingo_result_range: {
            throw std::out_of_range{std::string{str.data, str.size}};
        }
        default: {
            throw std::runtime_error{std::string{str.data, str.size}};
        }
    }
}

//! This function should be used to handle failing C API calls.
//!
//! It rethrows the current error as a C++ exception.
inline void handle_error(bool res) {
    if (!res) {
        raise_error();
    }
}

// Similar to handle_error but also reraises if the code is success.
inline void handle_error_no_code(bool res, int code) {
    if (!res) {
        raise_error();
    }
    if ((code & 65) == 65 || (code & 33) == 33) { // NOLINT
        clingo_string_t str;
        clingo_result_t rc = clingo_result_success;
        clingo_get_error(&rc, &str);
        if (rc != clingo_result_success) {
            raise_error();
        }
    }
}

template <typename> struct funptr_traits;

template <typename R, typename... As> struct funptr_traits<R (*)(As...)> {
    using return_type = R;
    using args_tuple = std::tuple<As...>;
    template <std::size_t N> using arg = std::tuple_element_t<N, args_tuple>;

    static constexpr std::size_t arity = sizeof...(As);
    using last = arg<arity - 1>;
};

template <auto F, class... As> auto call(As &&...args) {
    using Traits = funptr_traits<decltype(F)>;
    auto res = std::remove_pointer_t<typename Traits::last>{};
    if constexpr (std::is_same_v<typename Traits::return_type, void>) {
        F(std::forward<As>(args)..., &res);
    } else {
        handle_error(F(std::forward<As>(args)..., &res));
    }
    return res;
}

template <auto F> struct Free {
    template <typename Ptr> void operator()(Ptr p) const noexcept { F(p); }
};

template <class T> struct value_handle {
  public:
    using pointer = T::pointer;

    value_handle() = default;

    value_handle(const value_handle &other) : ptr_{other ? T::copy(other.ptr_) : nullptr} {}

    value_handle(value_handle &&other) noexcept : ptr_{std::exchange(other.ptr_, nullptr)} {}

    explicit value_handle(pointer ptr, bool copy) : ptr_{copy && ptr != nullptr ? T::copy(ptr) : ptr} {}

    ~value_handle() {
        if (*this) {
            T::free(ptr_);
        }
    }

    auto operator=(const value_handle &other) -> value_handle & {
        if (this != &other) {
            if (*this) {
                T::free(ptr_);
            }
            ptr_ = other ? T::copy(other.ptr_) : nullptr;
        }
        return *this;
    }

    auto operator=(value_handle &&other) noexcept -> value_handle & {
        if (this != &other) {
            if (*this) {
                T::free(ptr_);
            }
            ptr_ = std::exchange(other.ptr_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] auto get() const -> pointer { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

  private:
    pointer ptr_ = nullptr;
};

template <auto Copy, auto Free> struct value_handle_traits {
    using pointer = std::remove_pointer_t<typename funptr_traits<decltype(Copy)>::template arg<1>>;
    using const_pointer = funptr_traits<decltype(Copy)>::template arg<0>;
    static auto copy(pointer p) -> pointer {
        auto res = pointer{};
        handle_error(Copy(p, &res));
        return res;
    }
    static void free(const_pointer p) noexcept { Free(p); }
};

template <class T, auto F> using unique_handle = std::unique_ptr<T, Free<F>>;

//! Use std::transform to build a vector.
template <std::input_iterator It, std::sentinel_for<It> S, class Pred> auto transform(It begin, S end, Pred pred) {
    auto p = std::vector<std::invoke_result_t<Pred, std::iter_reference_t<It>>>{};
    p.reserve(std::distance(begin, end));
    std::transform(begin, end, std::back_inserter(p), pred);
    return p;
}

//! Use std::transform to build a vector.
template <std::ranges::input_range Rng, class Pred> auto transform(Rng &&rng, Pred pred) { // NOLINT
    return transform(std::ranges::begin(rng), std::ranges::end(rng), pred);
}

//! Compute the hash for the given type.
//!
//! This is a convenience wrapper around the std::hash struct.
template <class T> auto hash_value(T const &x) {
    return std::hash<T>{}(x);
}

//! Combine the given hash values.
inline auto hash_combine(size_t a, size_t b) -> size_t {
    // NOLINTBEGIN
    auto p = std::make_pair(a, b);
    return std::hash<std::string_view>{}(std::string_view(reinterpret_cast<char const *>(&p), sizeof(decltype(p))));
    // NOLINTEND
}

template <class T, class P> class intrusive_handle {
  public:
    intrusive_handle() = default;
    explicit intrusive_handle(P *ptr, bool inc = true) : ptr_{ptr} {
        if (inc) {
            T::acquire(ptr);
        }
    }
    intrusive_handle(intrusive_handle const &other) : intrusive_handle{other.ptr_} {}
    intrusive_handle(intrusive_handle &&other) noexcept : ptr_{std::exchange(other.ptr_, nullptr)} {}
    ~intrusive_handle() noexcept { T::release(ptr_); }
    // NOLINTNEXTLINE
    auto operator=(intrusive_handle const &other) -> intrusive_handle & {
        T::acquire(other.ptr_);
        T::release(ptr_);
        ptr_ = other.ptr_;
        return *this;
    }
    auto operator=(intrusive_handle &&other) noexcept -> intrusive_handle & {
        T::release(ptr_);
        ptr_ = std::exchange(other.ptr_, nullptr);
        return *this;
    }
    [[nodiscard]] auto get() const noexcept -> P * { return ptr_; }
    void reset(std::nullptr_t = nullptr) noexcept {
        T::release(ptr_);
        ptr_ = nullptr;
    }
    void reset(P *ptr, bool inc = true) {
        T::release(ptr_);
        ptr_ = ptr;
        if (inc) {
            T::acquire(ptr_);
        }
    }
    friend auto operator==(intrusive_handle const &p, std::nullptr_t) noexcept -> bool { return p.ptr_ == nullptr; }
    friend auto operator!=(intrusive_handle const &p, std::nullptr_t) noexcept -> bool { return p.ptr_ != nullptr; }
    friend auto operator==(std::nullptr_t, intrusive_handle const &p) noexcept -> bool { return p.ptr_ == nullptr; }
    friend auto operator!=(std::nullptr_t, intrusive_handle const &p) noexcept -> bool { return p.ptr_ != nullptr; }

  private:
    P *ptr_ = nullptr;
};

template <typename HT, typename PT> struct UserDataStorageTypes {
    using HolderType = HT;
    using PtrType = PT;
};
template <typename T> struct UserDataStorageTraits : UserDataStorageTypes<std::unique_ptr<T>, T *> {
    using ValueType = T;
    using is_holder = void;
};
template <typename T> struct UserDataStorageTraits<std::reference_wrapper<T>> : UserDataStorageTypes<T *, T *> {
    using is_ref = void;
};
template <typename T> struct UserDataStorageTraits<std::unique_ptr<T>> : UserDataStorageTypes<std::unique_ptr<T>, T *> {
    using is_holder = void;
};
template <> struct UserDataStorageTraits<std::nullptr_t> : UserDataStorageTypes<std::nullptr_t, std::nullptr_t> {
    using is_null = void;
};

//! Manager for user data passed to C callbacks.
//!
//! Manages ownership semantics and type-safe casting for user data stored as
//! void pointers. By default, user data is forwarded into a holder object.
//! Reference wrappers are stored as raw pointers, avoiding unnecessary copying
//! or moving of the underlying data. Types representing null pointers are
//! explicitly marked to indicate the absence of user data.
template <typename T> struct UserDataTraits {
    using StorageTraits = UserDataStorageTraits<std::remove_cvref_t<T>>;
    using PointerType = StorageTraits::PtrType;
    using ValueType = std::remove_pointer_t<PointerType>;
    using ReferenceType = std::add_lvalue_reference_t<PointerType>;

    //! True if there is (potentially null) user data.
    static constexpr auto has_data = !requires { typename StorageTraits::is_null; };

    //! Create the holder from the given data.
    template <typename U> static auto create(U &&data) -> StorageTraits::HolderType {
        if constexpr (requires { typename StorageTraits::ValueType; }) {
            return std::make_unique<typename StorageTraits::ValueType>(std::forward<U>(data));
        } else if constexpr (requires { typename StorageTraits::is_ref; }) {
            return &data.get();
        } else {
            return data;
        }
    }
    //! Get the value from the holder.
    static auto get(StorageTraits::HolderType &holder) -> PointerType {
        if constexpr (requires { typename StorageTraits::is_holder; }) {
            return holder.get();
        } else {
            return holder;
        }
    }
    //! Check whether the holder contains a value.
    static auto has_value(StorageTraits::HolderType &holder) -> bool { return get(holder) != nullptr; }
    //! Release the pointer to the value from the holder.
    static auto release(StorageTraits::HolderType &holder) -> StorageTraits::PtrType {
        if constexpr (requires { typename StorageTraits::is_holder; }) {
            return holder.release();
        } else {
            return holder;
        }
    }
    //! Cast the void pointer to the pointer type.
    static auto cast(void *ptr) -> StorageTraits::PtrType { return static_cast<StorageTraits::PtrType>(ptr); }
    //! Free the value pointed to by the void pointer.
    static void free(void *ptr) {
        if constexpr (requires { typename StorageTraits::is_holder; }) {
            typename StorageTraits::HolderType{cast(ptr)};
        }
    }
};

template <typename Value, typename Base, bool Null> struct IsUserData : std::is_base_of<Base, Value> {};

template <typename T, typename Base, bool Null>
struct IsUserData<std::reference_wrapper<T>, Base, Null> : std::is_base_of<Base, T> {};

template <typename T, typename Base, bool Null>
struct IsUserData<std::unique_ptr<T>, Base, Null> : std::is_base_of<Base, T> {};

template <typename Base, bool Null>
struct IsUserData<std::nullptr_t, Base, Null> : std::conditional_t<Null, std::true_type, std::false_type> {};

//! Checks whether a type can be used as user data.
//!
//! The type must either derive from the given base class or be a null pointer.
//! Additionally, reference wrappers and unique pointers to types deriving from
//! the base class are also accepted.
template <typename Value, typename Base, bool Null = true>
concept UserData = IsUserData<std::remove_cvref_t<Value>, Base, Null>::value;

template <typename T> class ArrowProxy {
  public:
    constexpr explicit ArrowProxy(T value) : value_(std::move(value)) {}
    constexpr auto operator->() -> T * { return &value_; }

  private:
    T value_;
};

template <class Seq> class RandomAccessIterator {
  public:
    using iterator_category = std::random_access_iterator_tag;
    using value_type = Seq::value_type;
    using size_type = Seq::size_type;
    using difference_type = Seq::difference_type;
    using pointer = Seq::pointer;
    using reference = Seq::reference;

    // NOTE: Added to fulfill the sentinel_for concept; should not be used.
    constexpr RandomAccessIterator() : view_{throw std::logic_error("invalid iterator")}, index_{0} {}
    constexpr RandomAccessIterator(Seq container, size_t index) noexcept : view_{std::move(container)}, index_{index} {}
    constexpr auto operator*() const -> reference { return view_.at(index_); }
    constexpr auto operator->() const -> pointer { return view_.at(index_); }
    constexpr auto operator++() -> RandomAccessIterator & {
        ++index_;
        return *this;
    }
    constexpr auto operator++(int) -> RandomAccessIterator {
        auto tmp = *this;
        ++index_;
        return tmp;
    }
    constexpr auto operator--() -> RandomAccessIterator & {
        --index_;
        return *this;
    }
    constexpr auto operator--(int) -> RandomAccessIterator {
        auto tmp = *this;
        --index_;
        return tmp;
    }
    constexpr auto operator-(const RandomAccessIterator &other) const -> difference_type {
        return static_cast<difference_type>(index_) - static_cast<difference_type>(other.index_);
    }
    constexpr auto operator+(difference_type n) const -> RandomAccessIterator {
        return RandomAccessIterator(view_, index_ + n);
    }
    friend constexpr auto operator+(difference_type n, RandomAccessIterator it) -> RandomAccessIterator {
        return RandomAccessIterator(it.view_, it.index_ + n);
    }
    constexpr auto operator-(difference_type n) const -> RandomAccessIterator {
        return RandomAccessIterator(view_, index_ - n);
    }
    constexpr auto operator+=(difference_type n) -> RandomAccessIterator & {
        index_ += n;
        return *this;
    }
    constexpr auto operator-=(difference_type n) -> RandomAccessIterator & {
        index_ -= n;
        return *this;
    }
    constexpr auto operator==(const RandomAccessIterator &other) const -> bool { return index_ == other.index_; }
    constexpr auto operator<=>(const RandomAccessIterator &other) const { return index_ <=> other.index_; }
    constexpr auto operator[](difference_type n) const -> reference { return view_.at(index_ + n); }

  private:
    Seq view_;
    size_t index_;
};

} // namespace Detail

//! @example version.cc
//! The example shows how to get version information.
//!
//! This is the C++ version of @ref version.c and produces the same output.
//!
//! ## Code ##

//! @addtogroup cpp_core
//! @{

//! A program id used for various kinds of indices.
using ProgramId = clingo_id_t;
//! A span of program ids.
using ProgramIdSpan = std::span<ProgramId const>;

//! A program atom.
using ProgramAtom = clingo_atom_t;
//! A span of program atoms.
using ProgramAtomSpan = std::span<ProgramAtom const>;

//! A program literal.
using ProgramLiteral = clingo_literal_t;
//! A span of program literals.
using ProgramLiteralSpan = std::span<ProgramLiteral const>;
//! A vector of program literals.
using ProgramLiteralVector = std::vector<ProgramLiteral>;

//! A solver literal.
using SolverLiteral = clingo_literal_t;
//! A span of solver literals.
using SolverLiteralSpan = std::span<SolverLiteral const>;
//! A list of solver literals.
using SolverLiteralList = std::initializer_list<SolverLiteral const>;
//! A vector of solver literals.
using SolverLiteralVector = std::vector<SolverLiteral>;

//! A weight used in sum aggregates and minimize constraints.
using Weight = clingo_weight_t;
//! A span of weights.
using WeightSpan = std::span<clingo_weight_t const>;

//! A weighted literal, which is a literal with an associated weight.
using WeightedLiteral = clingo_weighted_literal_t;
//! A span of weighted literals.
using WeightedLiteralSpan = std::span<WeightedLiteral const>;

//! A sum representing the sum of weights.
using Sum = int64_t;
//! A span of sums.
using SumSpan = std::span<Sum const>;

//! A span of string views.
using StringSpan = std::span<std::string_view const>;
//! A list of string views.
using StringList = std::initializer_list<std::string_view const>;

//! Enumeration of message codes.
enum class MessageCode : clingo_message_code_t // NOLINT
{
    //! a trace message
    trace = clingo_message_code_trace,
    //! a debug message
    debug = clingo_message_code_debug,
    //! an info message
    info = clingo_message_code_info,
    //! undefined operation in program
    operation_undefined = clingo_message_code_operation_undefined,
    //! undefined atom in program
    atom_undefined = clingo_message_code_atom_undefined,
    //! same file included multiple times
    file_included = clingo_message_code_file_included,
    //! global variable in tuple of aggregate element
    global_variable = clingo_message_code_global_variable,
    //! a warning message
    warn = clingo_message_code_warn,
    //! to report multiple errors; a corresponding runtime error is raised later
    error = clingo_message_code_error,
};

//! Flags to create library objects.
enum class LibraryFlags : clingo_lib_flags_t // NOLINT
{
    //! no flags set
    none = 0,
    //! use custom allocator for storing symbols
    slotted = clingo_lib_flags_slotted,
    //! create symbols in a thread-safe manner
    shared = clingo_lib_flags_shared,
    //! whether to enable fast release of libraries
    fast_release = clingo_lib_flags_fast_release,
};
//! Enable bitset operations on LibraryFlags.
CLINGO_ENABLE_BITSET_ENUM(LibraryFlags);

//! The main library class for managing global information.
//!
//! Library objects are reference counted. If the last reference goes out of
//! scope, all contained symbols are freed.
class Library {
  public:
    //! Constructs a library object.
    //!
    //! @param flags the flags to create the library with; by default, symbols are stored using the slotted allocator
    explicit Library(LibraryFlags flags = LibraryFlags::slotted)
        : rep_{Detail::call<clingo_lib_new>(static_cast<clingo_lib_flags_t>(flags)), false} {}
    //! Constructs a library object from an existing C representation.
    //!
    //! For internal use.
    //!
    //! @param rep the C representation of the library object
    //! @param acquire whether to acquire the library object
    explicit Library(clingo_lib_t *rep, bool acquire) : rep_{rep, acquire} {}

    //! Configure automatic garbage collection of the library's symbols.
    //!
    //! A collection is run once the number of symbols created since the last
    //! collection (or configuration) reaches the given factor times the number
    //! of symbols in the library after it, but at least the given minimum. A factor of zero disables
    //! automatic collection, which is the default.
    //!
    //! @param factor the factor (finite and non-negative)
    //! @param minimum the minimum number of symbols created before a collection
    void configure_collection(double factor, size_t minimum = 65536) {
        Detail::handle_error(clingo_lib_configure_collection(rep_.get(), factor, minimum));
    }

    //! Schedule a garbage collection of the library's symbols.
    //!
    //! The collection runs right away if no thread is using the library's
    //! symbols and otherwise at the next point where this is safe.
    //!
    //! @return whether the collection ran right away
    auto collect_symbols() -> bool { // NOLINT(readability-make-member-function-const)
        auto collected = false;
        Detail::handle_error(clingo_lib_collect_symbols(rep_.get(), &collected));
        return collected;
    }

    //! Casts the library object to its C representation.
    //!
    //! @param lib the library object to cast
    //! @return the C representation of the library object
    [[nodiscard]] friend auto c_cast(Library const &lib) -> clingo_lib_t * { return lib.rep_.get(); }

  private:
    friend class Detail::intrusive_handle<Library, clingo_lib_t>;

    static auto acquire(clingo_lib_t *ptr) { clingo_lib_acquire(ptr); }
    static auto release(clingo_lib_t *ptr) { clingo_lib_release(ptr); }

    Detail::intrusive_handle<Library, clingo_lib_t> rep_;
};

//! A string builder for constructing strings.
//!
//! Some API functions accept a string builder to construct strings in a
//! memory-efficient way.
//!
//! String builders have value semantics.
class StringBuilder {
  public:
    //! Construct an empty string builder.
    explicit StringBuilder() : bld_{Detail::call<clingo_string_builder_new>(), false} {}

    //! Cast the string builder to its C representation.
    //!
    //! @param bld the string builder to cast
    //! @return the C representation of the string builder
    [[nodiscard]] friend auto c_cast(StringBuilder &bld) -> clingo_string_builder_t * { return bld.bld_.get(); }

    //! Get a view of the string built by the string builder.
    //!
    //! @return the string view of the built string
    [[nodiscard]] auto str() const -> std::string_view {
        auto [data, size] = Detail::call<clingo_string_builder_string>(bld_.get());
        return {data, size};
    }

    //! Clear the string builder, removing all content.
    void clear() noexcept { clingo_string_builder_clear(bld_.get()); }

  private:
    using Traits = Detail::value_handle_traits<clingo_string_builder_copy, clingo_string_builder_free>;
    Detail::value_handle<Traits> bld_;
};

//! Enumeration of external types.
enum class ExternalType : clingo_external_type_t // NOLINT
{
    //! Allow an external to be assigned freely.
    free = clingo_external_type_free,
    //! Assign an external to true.
    true_ = clingo_external_type_true,
    //! Assign an external to false.
    false_ = clingo_external_type_false,
    //! No longer treat an atom as external.
    release = clingo_external_type_release,
};

//! Enumeration of heuristic types.
enum class HeuristicType : clingo_heuristic_type_t // NOLINT
{
    //! Set the level of an atom.
    level = clingo_heuristic_type_level,
    //! Configure which sign to choose for an atom.
    sign = clingo_heuristic_type_sign,
    //! Modify VSIDS factor of an atom.
    factor = clingo_heuristic_type_factor,
    //! Modify the initial VSIDS score of an atom.
    init = clingo_heuristic_type_init,
    //! Set the level of an atom and choose a positive sign.
    true_ = clingo_heuristic_type_true,
    //! Set the level of an atom and choose a negative sign.
    false_ = clingo_heuristic_type_false,
};

//! Class representing a position in a file.
//!
//! Positions implement value semantics supporting ordering and hashing.
class Position {
  public:
    //! Constructs a position from an existing C representation.
    //!
    //! For internal use.
    //!
    //! @param pos the C representation of the position
    explicit Position(clingo_position_t const *pos) : pos_{pos, true} {}

    //! Constructs a position from a file, line, and column.
    //!
    //! @param lib the library to store symbols
    //! @param file the file name
    //! @param line the line number (1-based)
    //! @param column the column number (1-based)
    explicit Position(Library const &lib, std::string_view file, size_t line, size_t column)
        : pos_{Detail::call<clingo_position_new>(c_cast(lib), file.data(), file.size(), line, column), false} {}

    //! Cast a position to its C representation.
    //!
    //! @param x the position to cast
    //! @return the C representation of the position
    friend auto c_cast(Position const &x) -> clingo_position_t const * { return x.pos_.get(); }

    //! Get the file name of the position.
    //!
    //! @return the file name as a string view
    [[nodiscard]] auto file() const -> std::string_view {
        auto [data, size] = Detail::call<clingo_position_file>(pos_.get());
        return {data, size};
    }

    //! Get the line number of the position.
    //!
    //! @return the line number (1-based)
    [[nodiscard]] auto line() const -> size_t { return clingo_position_line(pos_.get()); }

    //! Get the column number of the position.
    //!
    //! @return the column number (1-based)
    [[nodiscard]] auto column() const -> size_t { return clingo_position_column(pos_.get()); }

    //! Convert the position to a string representation.
    //!
    //! @return the string representation of the position
    [[nodiscard]] auto to_string() const -> std::string {
        auto bld = StringBuilder{};
        Detail::handle_error(clingo_position_to_string(pos_.get(), c_cast(bld)));
        return std::string{bld.str()};
    }

    //! Compute the hash of the position.
    //!
    //! There is also a corresponding specialization of std::hash.
    //!
    //! @return the hash value of the position
    [[nodiscard]] auto hash() const noexcept -> size_t { return clingo_position_hash(pos_.get()); }

    //! Compare two positions for equality.
    //!
    //! @param a the first position to compare
    //! @param b the second position to compare
    //! @return whether the two positions are equal
    friend auto operator==(Position const &a, Position const &b) noexcept -> bool {
        return clingo_position_equal(a.pos_.get(), b.pos_.get());
    }

    //! Compare two positions.
    //!
    //! @param a the first position to compare
    //! @param b the second position to compare
    //! @return the comparison result
    friend auto operator<=>(Position const &a, Position const &b) noexcept -> std::strong_ordering {
        return clingo_position_compare(a.pos_.get(), b.pos_.get()) <=> 0;
    }

  private:
    using Traits = Detail::value_handle_traits<clingo_position_copy, clingo_position_free>;
    Detail::value_handle<Traits> pos_;
};

//! Class representing a range in a file.
//!
//! Locations implement value semantics supporting ordering and hashing.
class Location {
  public:
    //! Constructs a location from an existing C representation.
    //!
    //! For internal use.
    //!
    //! @param loc the C representation of the location
    explicit Location(clingo_location_t const *loc) : loc_{loc, true} {}

    //! Constructs a location from a begin and end position.
    //!
    //! @param begin the position marking the beginning of the location
    //! @param end the position marking the end of the location
    explicit Location(Position const &begin, Position const &end)
        : loc_{Detail::call<clingo_location_new>(c_cast(begin), c_cast(end)), false} {}

    //! Cast the location to its C representation.
    //!
    //! @param x the location to cast
    //! @return the C representation of the location
    friend auto c_cast(Location const &x) -> clingo_location_t const * { return x.loc_.get(); }

    //! Get the position marking the beginning of the location.
    //!
    //! @return the position marking the beginning of the location
    [[nodiscard]] auto begin() const -> Position { return Position{clingo_location_begin(loc_.get())}; }

    //! Get the position marking the end of the location.
    //!
    //! @return the position marking the end of the location
    [[nodiscard]] auto end() const -> Position { return Position{clingo_location_end(loc_.get())}; }

    //! Convert the location to a string representation.
    //!
    //! @return the string representation of the location
    [[nodiscard]] auto to_string() const -> std::string {
        auto bld = StringBuilder{};
        Detail::handle_error(clingo_location_to_string(loc_.get(), c_cast(bld)));
        return std::string{bld.str()};
    }

    //! Get a hash value for the location.
    //!
    //! There is also a corresponding specialization of std::hash.
    //!
    //! @return the hash value of the location
    [[nodiscard]] auto hash() const noexcept -> size_t { return clingo_location_hash(loc_.get()); }

    //! Compare two locations for equality.
    //!
    //! @param a the first location to compare
    //! @param b the second location to compare
    //! @return whether the two locations are equal
    friend auto operator==(Location const &a, Location const &b) noexcept -> bool {
        return clingo_location_equal(a.loc_.get(), b.loc_.get());
    }

    //! Compare two locations.
    //!
    //! @param a the first location to compare
    //! @param b the second location to compare
    //! @return the comparison result
    friend auto operator<=>(Location const &a, Location const &b) noexcept -> std::strong_ordering {
        return clingo_location_compare(a.loc_.get(), b.loc_.get()) <=> 0;
    }

  private:
    using Traits = Detail::value_handle_traits<clingo_location_copy, clingo_location_free>;
    Detail::value_handle<Traits> loc_;
};

namespace Detail {

//! Report an exception thrown by a logger output.
inline void report_logger_error(std::exception_ptr const &exc) noexcept {
    try {
        std::rethrow_exception(exc);
    } catch (std::exception const &e) {
        fprintf(stderr, "logging failed: %s\n", e.what()); // NOLINT(cppcoreguidelines-pro-type-vararg)
    } catch (...) {
        fprintf(stderr, "logging failed\n"); // NOLINT(cppcoreguidelines-pro-type-vararg)
    }
    fflush(stderr);
}

} // namespace Detail

//! A note attached to a message pointing to related source code.
struct Note {
    std::string_view text;             //!< The text of the note.
    Location const *location{nullptr}; //!< The location of the note (may be nullptr).
};

//! A message reported via a logger.
//!
//! The texts include neither locations nor message codes.
struct Message {
    MessageCode code;                  //!< The message code.
    std::string_view text;             //!< The text of the message.
    Location const *location{nullptr}; //!< The location of the message (may be nullptr).
    std::span<Note const> notes;       //!< The notes of the message.
};

//! A logger deciding which messages are reported and passing them on.
//!
//! A logger drops messages below its log level and with disabled codes, and
//! reports at most its limit of info messages and warnings; trace and debug
//! messages do not count. Errors are always reported and do not count either.
//! Reported messages are passed to the output function of the logger or, if
//! it has none, printed to stderr in the form `<location>: <type>: <message>`
//! followed by one line `<location>: note: <message>` per note.
//!
//! Loggers are reference counted and copies refer to the same logger. Objects
//! reporting messages, like Control, keep a reference to the logger they are
//! given and create their own default logger otherwise. Sharing a logger
//! shares its settings and limit; command-line options like `-W` configure the
//! logger of the control object, also if it is shared.
//!
//! All member functions can be called concurrently. The output function can be
//! called concurrently, too, for example, from solver threads. It may report
//! messages itself but must not wait for other threads that might report
//! messages. Exceptions thrown by it are reported on stderr. When solving with
//! SolveFlags::lock, warnings of the solver might be printed to stderr instead
//! of being passed to the output function.
class Logger {
  public:
    //! The function to output reported messages.
    //!
    //! The message is only valid during the call.
    using Output = std::function<void(Message const &message)>;

    //! The default message limit.
    static constexpr size_t default_limit = 25;

    //! Create a logger printing reported messages to stderr.
    //!
    //! @param limit the message limit (0 for no limit)
    explicit Logger(size_t limit = default_limit)
        : rep_{Detail::call<clingo_logger_new>(nullptr, nullptr, nullptr, limit), false} {}

    //! Create a logger passing reported messages to the given output function.
    //!
    //! @param output the output function (empty to print to stderr)
    //! @param limit the message limit (0 for no limit)
    explicit Logger(Output output, size_t limit = default_limit) : rep_{make_(std::move(output), limit), false} {}

    //! Create a logger printing reported messages to stderr.
    //!
    //! This overload makes `Logger{nullptr, limit}` select the stderr logger
    //! instead of the internal constructor. It is a template so that integer
    //! literals still select the limit-only constructor.
    //!
    //! @param limit the message limit (0 for no limit)
    template <class T>
        requires std::is_same_v<T, std::nullptr_t>
    explicit Logger([[maybe_unused]] T output, size_t limit = default_limit) : Logger{limit} {}

    //! Construct a logger from an existing C representation.
    //!
    //! For internal use.
    //!
    //! @param rep the C representation of the logger
    //! @param acquire whether to acquire the logger
    explicit Logger(clingo_logger_t *rep, bool acquire) : rep_{rep, acquire} {}

    //! Decide whether a message with the given code is reported.
    //!
    //! Info messages and warnings count against the limit, so if the function
    //! returns true, the message has to be passed to print().
    //!
    //! @param code the message code
    //! @return whether to report the message
    [[nodiscard]] auto check(MessageCode code) const -> bool {
        return clingo_logger_check(rep_.get(), static_cast<clingo_message_code_t>(code));
    }

    //! Output a message unconditionally.
    //!
    //! Notes can be passed inline using std::to_array; temporary texts stay
    //! valid until the end of the call:
    //! @code{.cpp}
    //! logger.print(MessageCode::error, std::format("redefinition of {}", name), &loc,
    //!              std::to_array<Note>({{std::format("previous definition of {}", name), &prev_loc},
    //!                                   {"definitions must be unique"}}));
    //! @endcode
    //!
    //! @param code the message code
    //! @param text the text of the message
    //! @param location the location of the message (may be nullptr)
    //! @param notes the notes of the message
    void print(MessageCode code, std::string_view text, Location const *location = nullptr,
               std::span<Note const> notes = {}) const {
        print(Message{code, text, location, notes});
    }

    //! Output a message unconditionally.
    //!
    //! @param message the message
    void print(Message const &message) const {
        auto c_notes = std::vector<clingo_note_t>{};
        c_notes.reserve(message.notes.size());
        for (auto const &note : message.notes) {
            c_notes.push_back({
                note.text.data(),
                note.text.size(),
                note.location != nullptr ? c_cast(*note.location) : nullptr,
            });
        }
        auto c_msg = clingo_message_t{
            static_cast<clingo_message_code_t>(message.code),
            message.text.data(),
            message.text.size(),
            message.location != nullptr ? c_cast(*message.location) : nullptr,
            c_notes.data(),
            c_notes.size(),
        };
        clingo_logger_print(rep_.get(), &c_msg);
    }

    //! Report a message if check() accepts it.
    //!
    //! @param code the message code
    //! @param text the text of the message
    //! @param location the location of the message (may be nullptr)
    //! @param notes the notes of the message
    void log(MessageCode code, std::string_view text, Location const *location = nullptr,
             std::span<Note const> notes = {}) const {
        log(Message{code, text, location, notes});
    }

    //! Report a message if check() accepts it.
    //!
    //! @param message the message
    void log(Message const &message) const {
        if (check(message.code)) {
            print(message);
        }
    }

    //! Enable or disable messages with the given code.
    //!
    //! Errors cannot be disabled.
    //!
    //! @param code the message code
    //! @param enable whether to enable the messages
    void enable(MessageCode code, bool enable) const {
        clingo_logger_enable(rep_.get(), static_cast<clingo_message_code_t>(code), enable);
    }

    //! Check whether messages with the given code might be reported.
    //!
    //! Unlike check(), this only takes the log level and the disabled message
    //! codes into account.
    //!
    //! @param code the message code
    //! @return whether the messages are enabled
    [[nodiscard]] auto enabled(MessageCode code) const -> bool {
        return clingo_logger_enabled(rep_.get(), static_cast<clingo_message_code_t>(code));
    }

    //! Set the message limit and reset the number of reported messages.
    //!
    //! @param limit the message limit (0 for no limit)
    void limit(size_t limit) const { clingo_logger_set_limit(rep_.get(), limit); }

    //! Get the message limit.
    //!
    //! @return the message limit (0 for no limit)
    [[nodiscard]] auto limit() const -> size_t { return clingo_logger_get_limit(rep_.get()); }

    //! Set the log level.
    //!
    //! Messages with codes below the level are dropped; errors are always
    //! reported. The default level is MessageCode::info.
    //!
    //! @param level the message code acting as log level
    void level(MessageCode level) const {
        clingo_logger_set_level(rep_.get(), static_cast<clingo_message_code_t>(level));
    }

    //! Get the log level.
    //!
    //! @return the message code acting as log level
    [[nodiscard]] auto level() const -> MessageCode {
        return static_cast<MessageCode>(clingo_logger_get_level(rep_.get()));
    }

    //! Cast the logger to its C representation.
    //!
    //! @param logger the logger to cast
    //! @return the C representation of the logger
    [[nodiscard]] friend auto c_cast(Logger const &logger) -> clingo_logger_t * { return logger.rep_.get(); }

  private:
    friend class Detail::intrusive_handle<Logger, clingo_logger_t>;

    static auto acquire(clingo_logger_t *ptr) { clingo_logger_acquire(ptr); }
    static auto release(clingo_logger_t *ptr) { clingo_logger_release(ptr); }

    static void output_(clingo_message_t const *message, void *data) {
        try {
            auto const &output = *static_cast<Output *>(data);
            auto c_notes = std::span{message->notes, message->notes_size};
            // NOTE: the locations are reserved upfront so that pointers to them stay valid
            auto locs = std::vector<Location>{};
            locs.reserve(c_notes.size() + 1);
            auto notes = std::vector<Note>{};
            notes.reserve(c_notes.size());
            for (auto const &note : c_notes) {
                Location const *loc = nullptr;
                if (note.location != nullptr) {
                    loc = &locs.emplace_back(note.location);
                }
                notes.push_back({{note.text, note.size}, loc});
            }
            Location const *loc = nullptr;
            if (message->location != nullptr) {
                loc = &locs.emplace_back(message->location);
            }
            output(Message{static_cast<MessageCode>(message->code), {message->text, message->size}, loc, notes});
        } catch (...) {
            Detail::report_logger_error(std::current_exception());
        }
    }
    //! Create a C logger taking over the output function (also on failure).
    static auto make_(Output output, size_t limit) -> clingo_logger_t * {
        if (!output) {
            return Detail::call<clingo_logger_new>(nullptr, nullptr, nullptr, limit);
        }
        auto data = std::make_unique<Output>(std::move(output));
        return Detail::call<clingo_logger_new>(output_, free_, data.release(), limit);
    }
    static void free_(void *data) {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
        delete static_cast<Output *>(data);
    }

    Detail::intrusive_handle<Logger, clingo_logger_t> rep_;
};

namespace Detail {

//! Get the C representation of an optional logger.
inline auto c_logger(Logger const *logger) -> clingo_logger_t * {
    return logger != nullptr ? c_cast(*logger) : nullptr;
}

} // namespace Detail

namespace Version {
//! The major version number of the Clingo library.
inline constexpr int major = CLINGO_VERSION_MAJOR;
//! The minor version number of the Clingo library.
inline constexpr int minor = CLINGO_VERSION_MINOR;
//! The revision number of the Clingo library.
inline constexpr int revision = CLINGO_VERSION_REVISION;
} // namespace Version

//! Get the version of the Clingo library as a tuple.
//!
//! @return a tuple containing the major, minor, and revision version numbers
inline auto version() -> std::tuple<int, int, int> {
    int major = 0;
    int minor = 0;
    int revision = 0;
    clingo_version(&major, &minor, &revision);
    return {major, minor, revision};
}

//! @}

} // namespace Clingo

namespace std {

//! Helper to compute the hash of a position.
template <> struct hash<Clingo::Position> {
    //! Compute the hash of a position.
    //!
    //! @param x the position
    //! @return the hash value
    auto operator()(Clingo::Position const &x) const noexcept -> size_t { return x.hash(); }
};

//! Helper to compute the hash of a location.
template <> struct hash<Clingo::Location> {
    //! Compute the hash of a location.
    //!
    //! @param x the location
    //! @return the hash value
    auto operator()(Clingo::Location const &x) const noexcept -> size_t { return x.hash(); }
};

} // namespace std
