#pragma once

#include <clingo/core/number.hh>

#include <clingo/util/hash.hh>
#include <clingo/util/immutable_array.hh>
#include <clingo/util/print.hh>
#include <clingo/util/unordered_set.hh>

#include <optional>
#include <ostream>
#include <span>
#include <tuple>

namespace CppClingo {

//! @addtogroup core_symbol
//! @{

//! Reference to a string stored in a symbol store.
class String {
  public:
    //! Construct an empty string.
    //!
    //! Empty strings exist independently of symbol stores.
    constexpr String() = default;

    //! Manually increment the reference count of the string.
    //!
    //! The check for the empty string is inline to avoid function calls for
    //! moved-from strings.
    void acquire() const noexcept {
        if (rep_ != 0) {
            acquire_();
        }
    }
    //! Manually decrement the reference count of the string.
    void release() const noexcept {
        if (rep_ != 0) {
            release_();
        }
    }

    //! Convert a string to its integer representation.
    static auto to_rep(String str) noexcept -> uint64_t { return static_cast<uint64_t>(str.rep_); }
    //! Construct a string from its integer representation.
    static auto from_rep(uint64_t rep) noexcept -> String { return String{static_cast<uintptr_t>(rep)}; }

    //! Get the underlying C string.
    //!
    //! The lifetime is tied to that of the reference.
    [[nodiscard]] auto c_str() const -> const char *;
    //! Get a string view.
    //!
    //! The lifetime is tied to that of the reference.
    [[nodiscard]] auto view() const -> std::string_view;
    //! Get the underlying character array.
    //!
    //! The lifetime is tied to that of the reference.
    [[nodiscard]] auto data() const -> const char *;
    //! Test if the string is empty.
    [[nodiscard]] auto empty() const -> bool;
    //! Get the length of the string.
    [[nodiscard]] auto size() const -> size_t;
    //! Check if the string starts with the given string.
    [[nodiscard]] auto starts_with(std::string_view prefix) const -> bool;

    //! Compute the hash of the string.
    [[nodiscard]] auto hash() const -> size_t;

    //! Equality compare two strings.
    friend auto operator==(String a, String b) -> bool {
#ifdef CLINGO_GC_STRESS
        a.touch_();
        b.touch_();
#endif
        return a.rep_ == b.rep_;
    }
    //! Equality compare a string and a string view.
    friend auto operator==(String a, std::string_view b) -> bool { return a.view() == b; }
    //! Equality compare a string view and a string.
    friend auto operator==(std::string_view a, String b) -> bool { return a == b.view(); }

    //! Less than compare two strings.
    friend auto operator<=>(String a, String b) -> std::strong_ordering { return a.view() <=> b.view(); }
    //! Less than compare two strings.
    friend auto operator<=>(std::string_view a, String b) -> std::strong_ordering { return a <=> b.view(); }
    //! Less than compare two strings.
    friend auto operator<=>(String a, std::string_view b) -> std::strong_ordering { return a.view() <=> b; }

    //! Output the given string.
    friend auto operator<<(std::ostream &out, String const &str) -> std::ostream &;

    //! Append the given string to the buffer.
    friend auto operator<<(Util::OutputBuffer &out, String const &str) -> Util::OutputBuffer &;

  private:
    void acquire_() const noexcept;
    void release_() const noexcept;

    constexpr explicit String(uintptr_t rep) noexcept : rep_{rep} {}
#ifdef CLINGO_GC_STRESS
    //! Read the representation of the string.
    //!
    //! In stress mode, equality comparisons read the representation, so that
    //! the address sanitizer reports comparisons with collected strings.
    void touch_() const noexcept {
        if (rep_ != 0) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            [[maybe_unused]] char const byte = *reinterpret_cast<char const volatile *>(rep_);
        }
    }
#endif
    uintptr_t rep_ = 0;
};

//! A set of strings.
using StringSet = Util::unordered_set<String>;
//! A vector of strings.
using StringVec = std::vector<String>;
//! A span of strings.
using StringSpan = std::span<String const>;

//! Class managing the lifetime of a String.
//!
//! References held by this class are not collected by the gc method of the
//! symbol store.
class SharedString {
  public:
    //! Construct an empty string.
    constexpr SharedString() = default;
    //! Take ownership of the string reference.
    explicit SharedString(String ref, bool acquire = true) noexcept : ref_{ref} {
        if (acquire) {
            ref.acquire();
        }
    }
    //! Release ownership of the held string reference.
    ~SharedString() { ref_.release(); }
    //! Copy constructor.
    SharedString(SharedString const &other) noexcept : ref_{other.ref_} { ref_.acquire(); }
    //! Move constructor.
    SharedString(SharedString &&other) noexcept { std::swap(other.ref_, ref_); }
    //! Copy assignment.
    auto operator=(SharedString const &other) noexcept -> SharedString & {
        if (&other != this) {
            ref_.release();
            ref_ = other.ref_;
            ref_.acquire();
        }
        return *this;
    }
    //! Move assignment.
    auto operator=(SharedString &&other) noexcept -> SharedString & {
        if (&other != this) {
            ref_.release();
            ref_ = other.ref_;
            other.ref_ = String::from_rep(0);
        }
        return *this;
    }
    //! Get the contained string reference.
    [[nodiscard]] auto get() const -> String const & { return ref_; }
    //! Get the contained string reference.
    [[nodiscard]] auto operator*() const -> String const & { return ref_; }
    //! Get the contained string reference.
    [[nodiscard]] auto operator->() const -> String const * { return &ref_; }
    //! Get an integer representation of the string.
    //!
    //! To correctly free the string, it has to passed to from_rep again.
    [[nodiscard]] static auto to_rep(SharedString sym) -> uint64_t {
        auto ret = std::exchange(sym.ref_, String{});
        return String::to_rep(ret);
    }
    //! Construct a string from its representation.
    [[nodiscard]] static auto from_rep(uint64_t repr) -> SharedString {
        return SharedString{String::from_rep(repr), false};
    }

    //! Compute the hash of the string.
    [[nodiscard]] auto hash() const -> size_t { return CppClingo::Util::value_hash(ref_); }

    //! Equality compare two strings.
    friend auto operator==(SharedString const &a, SharedString const &b) -> bool { return a.ref_ == b.get(); }
    //! Equality compare two strings.
    friend auto operator==(SharedString const &a, String const &b) -> bool { return a.ref_ == b; }
    //! Equality compare two strings.
    friend auto operator==(String const &a, SharedString const &b) -> bool { return a == b.get(); }
    //! Equality compare two strings.
    friend auto operator==(std::string_view a, SharedString const &b) -> bool { return a == b->view(); }
    //! Equality compare two strings.
    friend auto operator==(SharedString const &a, std::string_view b) -> bool { return a->view() == b; }

    //! Compare two strings.
    friend auto operator<=>(SharedString const &a, SharedString const &b) -> std::strong_ordering {
        return a.get() <=> b.get();
    }
    //! Compare two strings.
    friend auto operator<=>(SharedString const &a, String const &b) -> std::strong_ordering { return a.get() <=> b; }
    //! Compare two strings.
    friend auto operator<=>(String const &a, SharedString const &b) -> std::strong_ordering { return a <=> b.get(); }
    //! Equality compare two strings.
    friend auto operator<=>(std::string_view a, SharedString const &b) -> std::strong_ordering {
        return a <=> b->view();
    }
    //! Equality compare two strings.
    friend auto operator<=>(SharedString const &a, std::string_view b) -> std::strong_ordering {
        return a->view() <=> b;
    }

  private:
    String ref_;
};

//! A string that stays alive as long as the symbol store it was created with.
//!
//! Static strings are meant for strings that are used very often but are
//! rarely distinct like file names in locations. They are created via
//! SymbolStore::static_string, which keeps them alive until the store is
//! destroyed. Hence, they do not have to be reference counted and are
//! trivially copyable.
class StaticString {
  public:
    //! Construct an empty string.
    constexpr StaticString() = default;

    //! Get the underlying string.
    [[nodiscard]] auto get() const noexcept -> String const & { return str_; }
    //! Get the underlying string.
    [[nodiscard]] auto operator*() const noexcept -> String const & { return str_; }
    //! Access the underlying string.
    [[nodiscard]] auto operator->() const noexcept -> String const * { return &str_; }

    //! Compare two strings.
    friend auto operator==(StaticString const &a, StaticString const &b) -> bool { return a.str_ == b.str_; }
    //! Compare two strings.
    friend auto operator<=>(StaticString const &a, StaticString const &b) -> std::strong_ordering {
        return a.str_ <=> b.str_;
    }

  private:
    friend class SymbolStore;

    constexpr explicit StaticString(String str) noexcept : str_{str} {}

    String str_;
};

//! A set of strings.
using SharedStringSet = Util::unordered_set<SharedString>;
//! A vector of strings.
using SharedStringVec = std::vector<SharedString>;
//! An array of strings.
using SharedStringArray = Util::immutable_array<SharedString>;
//! A vector of strings.
using SharedStringSpan = std::span<SharedString const>;

//! Convert a shared string pointer into a string pointer.
inline auto as_string_ptr(SharedString const *ptr) -> String const * {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<String const *>(ptr);
}

//! Convert a collection of shared strings into a string span.
template <class T> inline auto as_string_span(T const &vec) -> StringSpan {
    return {as_string_ptr(vec.data()), vec.size()};
}

//! Convert a string pointer into a shared string pointer.
inline auto as_shared_string_ptr(String const *ptr) -> SharedString const * {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<SharedString const *>(ptr);
}

//! Convert a collection of strings into a shared string span.
template <class T> inline auto as_shared_string_span(T const &vec) -> SharedStringSpan {
    return {as_shared_string_ptr(vec.data()), vec.size()};
}

//! Enumeration of available symbols types.
//!
//! See the documentation of the corresponding functions in the SymbolStore.
enum class SymbolType : uint8_t { number, sup, inf, string, tuple, function };

class Symbol;
//! A span of symbols.
using SymbolSpan = std::span<Symbol const>;
//! A vector of symbols.
using SymbolVec = std::vector<Symbol>;
//! Assignment mapping variables to symbols.
using Assignment = std::vector<std::optional<Symbol>>;

//! The representation of symbols.
//!
//! The constants are exposed to enable fast paths in inline functions. They
//! are an implementation detail and should not be used outside of the core
//! library.
namespace SymbolRep {

//! The number of bits storing the type of a symbol.
constexpr auto TYPE_SIZE = static_cast<uint64_t>(3);
//! The mask to extract the type of a symbol.
constexpr auto TYPE_MASK = static_cast<uint64_t>((1 << TYPE_SIZE) - 1);
//! The number of bits storing the extended type of numbers and constants.
constexpr auto EXT_TYPE_SIZE = static_cast<uint64_t>(TYPE_SIZE + 2);
//! The mask to extract the extended type of numbers and constants.
constexpr auto EXT_TYPE_MASK = static_cast<uint64_t>((1 << EXT_TYPE_SIZE) - 1);
//! The representation bits that are unset for small numbers.
constexpr uint64_t SMALL_NUM_MASK = 0xFFFFFFFF;
//! The position of the value in the representation of small numbers.
constexpr uint64_t SMALL_NUM_SHIFT = 32;
//! The offset of the cached hash in the representations of strings, tuples, and functions.
constexpr uint64_t HASH_OFFSET = sizeof(size_t);

//! The types of symbols stored in the lower bits of their representation.
// NOLINTNEXTLINE(performance-enum-size,cppcoreguidelines-use-enum-class)
enum RepType : uint64_t {
    REP_NUM_OR_CONSTANT = 0, //!< a small number, infimum, or supremum
    REP_STR = 1,             //!< a string
    REP_TUP = 2,             //!< a tuple
    REP_SIGNED_ID = 3,       //!< a classically negated constant
    REP_ID = 4,              //!< a constant
    REP_SIGNED_FUN = 5,      //!< a classically negated function
    REP_FUN = 6,             //!< a function
    REP_BIGINT = 7,          //!< a number not fitting into 32 bits
};

//! The extended types of symbols with type REP_NUM_OR_CONSTANT.
// NOLINTNEXTLINE(performance-enum-size,cppcoreguidelines-use-enum-class)
enum ExtRepType : uint64_t {
    EXT_REP_NUM = 0,              //!< a small number
    EXT_REP_INF = 1 << TYPE_SIZE, //!< the infimum
    EXT_REP_SUP = 2 << TYPE_SIZE, //!< the supremum
};

} // namespace SymbolRep

//! Variant-like class to store symbols stored in a symbol store.
class Symbol {
  public:
    //! Create a reference to number zero.
    //!
    //! Number zero can exist independently of a symbol store.
    constexpr Symbol() = default;
    //! Get the type of the symbol.
    [[nodiscard]] auto type() const noexcept -> SymbolType;
    //! Get the numeric value of the symbol.
    [[nodiscard]] auto num() const noexcept -> Number const &;
    //! Get the numeric value of the symbol if it is a number fitting into 32 bits.
    //!
    //! This is a fast alternative to checking the type and calling num() for
    //! the common case of small numbers.
    [[nodiscard]] auto small_num() const noexcept -> std::optional<int32_t> {
        // NOTE: small numbers are stored in the upper 32 bits and are the only
        // symbols whose lower 32 bits are all unset
        if ((rep_ & SymbolRep::SMALL_NUM_MASK) == 0) {
            return static_cast<int32_t>(rep_ >> SymbolRep::SMALL_NUM_SHIFT);
        }
        return std::nullopt;
    }
    //! Get the (raw) string value of the symbol.
    [[nodiscard]] auto str() const noexcept -> String;
    //! Get the name of the symbol.
    [[nodiscard]] auto name() const noexcept -> String;
    //! Get the arguments of the symbol.
    [[nodiscard]] auto args() const noexcept -> SymbolSpan;
    //! Flip the classical sign of the symbol.
    [[nodiscard]] auto flip_classical_sign() const -> std::optional<Symbol>;
    //! Check whether the symbol has a sign.
    //!
    //! Returns true for negative integers and negated functions.
    [[nodiscard]] auto has_sign() const -> bool;
    //! Check whether the symbol has a sign.
    //!
    //! Returns true for negated functions.
    [[nodiscard]] auto has_classical_sign() const -> bool;

    //! Compute the hash of the symbol.
    //!
    //! The hash depends only on the structure of the symbol and not on where
    //! it is stored. Strings, tuples, and functions cache their structural
    //! hash in their representation.
    [[nodiscard]] auto hash() const -> size_t {
        auto type = rep_ & SymbolRep::TYPE_MASK;
        auto ptr = rep_ & ~SymbolRep::TYPE_MASK;
        // NOTE: all types between REP_STR and REP_FUN store a hash
        if (type - SymbolRep::REP_STR <= SymbolRep::REP_FUN - SymbolRep::REP_STR && ptr != 0) [[likely]] {
            // NOTE: the cached hash is already mixed, the type distinguishes symbols sharing a representation
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            return *reinterpret_cast<size_t const *>(ptr + SymbolRep::HASH_OFFSET) ^ type;
        }
        if (type == SymbolRep::REP_BIGINT) {
            return num().hash();
        }
        return CppClingo::Util::value_hash(rep_);
    }

    //! Get the signature of the symbol.
    //!
    //! Returns `std::nullopt` if the symbol is not a function.
    [[nodiscard]] auto signature() const -> std::optional<std::tuple<String, size_t, bool>>;

    //! Compare two symbols.
    friend auto compare(Symbol const &a, Symbol const &b) -> int;
    //! Compare two symbols.
    friend auto compare(Number const &a, Symbol const &b) -> int;
    //! Compare two symbols.
    friend auto compare(Symbol const &a, Number const &b) -> int;

    //! Equality compare two symbols.
    friend auto operator==(Symbol const &a, Symbol const &b) -> bool {
#ifdef CLINGO_GC_STRESS
        a.touch_();
        b.touch_();
#endif
        return a.rep_ == b.rep_;
    }
    //! Equality compare numbers and symbols.
    //!
    //! NOTE: big numbers have to be compared by value because a number does
    //! not share the representation of a symbol stored in a symbol store.
    friend auto operator==(Number const &a, Symbol const &b) -> bool { return compare(a, b) == 0; }
    //! Equality compare numbers and symbols.
    friend auto operator==(Symbol const &a, Number const &b) -> bool { return compare(a, b) == 0; }

    //! Compare two symbols.
    friend auto operator<=>(Symbol const &a, Symbol const &b) -> std::strong_ordering { return compare(a, b) <=> 0; }
    //! Compare symbols and numbers.
    friend auto operator<=>(Number const &a, Symbol const &b) -> std::strong_ordering { return compare(a, b) <=> 0; }
    //! Compare symbols and numbers.
    friend auto operator<=>(Symbol const &a, Number const &b) -> std::strong_ordering { return compare(a, b) <=> 0; }

    //! Get the representation of the symbol.
    static auto to_rep(Symbol sym) noexcept -> uint64_t { return sym.rep_; }
    //! Create a symbol from its representation.
    static auto from_rep(uint64_t rep) noexcept -> Symbol { return Symbol{rep}; }

    //! Manually increment the reference count of the symbol.
    //!
    //! The check whether the symbol is reference counted is inline to avoid
    //! function calls for numbers and moved-from symbols.
    void acquire() const noexcept {
        if (counted_()) {
            acquire_();
        }
    }
    //! Manually decrement the reference count of the symbol.
    void release() const noexcept {
        if (counted_()) {
            release_();
        }
    }

    //! Output the given symbol.
    friend auto operator<<(std::ostream &out, Symbol const &sym) -> std::ostream &;

    //! Output the symbol to the given buffer.
    friend auto operator<<(Util::OutputBuffer &out, Symbol const &sym) -> Util::OutputBuffer &;

  private:
    //! Check whether the symbol might hold a reference count.
    [[nodiscard]] auto counted_() const noexcept -> bool {
        return (rep_ & SymbolRep::TYPE_MASK) != SymbolRep::REP_NUM_OR_CONSTANT && (rep_ & ~SymbolRep::TYPE_MASK) != 0;
    }
    void acquire_() const noexcept;
    void release_() const noexcept;
#ifdef CLINGO_GC_STRESS
    //! Read the representation of the symbol.
    //!
    //! In stress mode, equality comparisons read the representation, so that
    //! the address sanitizer reports comparisons with collected symbols.
    void touch_() const noexcept {
        if (counted_()) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            [[maybe_unused]] char const byte = *reinterpret_cast<char const volatile *>(rep_ & ~SymbolRep::TYPE_MASK);
        }
    }
#endif

    explicit Symbol(uint64_t repr) noexcept : rep_{repr} {}
    uint64_t rep_ = 0;
};

inline auto Symbol::type() const noexcept -> SymbolType {
    switch (rep_ & SymbolRep::TYPE_MASK) {
        case SymbolRep::REP_NUM_OR_CONSTANT: {
            switch (rep_ & SymbolRep::EXT_TYPE_MASK) {
                case SymbolRep::EXT_REP_NUM: {
                    return SymbolType::number;
                }
                case SymbolRep::EXT_REP_INF: {
                    return SymbolType::inf;
                }
                default: {
                    return SymbolType::sup;
                }
            }
        }
        case SymbolRep::REP_STR: {
            return SymbolType::string;
        }
        case SymbolRep::REP_TUP: {
            return SymbolType::tuple;
        }
        case SymbolRep::REP_BIGINT: {
            return SymbolType::number;
        }
        default: {
            return SymbolType::function;
        }
    }
}

//! Class managing the lifetime of a Symbol.
//!
//! References held by this class are not collected by the gc method of the
//! symbol store.
class SharedSymbol {
  public:
    //! Create a symbol for number zero.
    //!
    //! Number zero can exist independently of a symbol store.
    constexpr SharedSymbol() noexcept = default;
    //! Take ownership of the symbol.
    explicit SharedSymbol(Symbol sym, bool acquire = true) noexcept : ref_{sym} {
        if (acquire) {
            ref_.acquire();
        }
    }
    //! Release ownership of the held symbol.
    ~SharedSymbol() { ref_.release(); }
    //! Copy constructor.
    SharedSymbol(SharedSymbol const &sym) noexcept : ref_{sym.ref_} { ref_.acquire(); }
    //! Move constructor.
    SharedSymbol(SharedSymbol &&sym) noexcept { std::swap(sym.ref_, ref_); }
    //! Copy assignment.
    auto operator=(SharedSymbol const &sym) noexcept -> SharedSymbol & {
        if (&sym != this) {
            ref_.release();
            ref_ = sym.ref_;
            ref_.acquire();
        }
        return *this;
    }
    //! Move assignment.
    auto operator=(SharedSymbol &&sym) noexcept -> SharedSymbol & {
        if (&sym != this) {
            ref_.release();
            ref_ = sym.ref_;
            sym.ref_ = Symbol::from_rep(0);
        }
        return *this;
    }
    //! Get a reference to the contained symbol.
    //!
    //! The lifetime is tied to the symbol.
    [[nodiscard]] auto get() const -> Symbol const & { return ref_; }
    //! Get the contained string reference.
    [[nodiscard]] auto operator*() const -> Symbol const & { return ref_; }
    //! Get the contained string reference.
    [[nodiscard]] auto operator->() const -> Symbol const * { return &ref_; }
    //! Get an integer representation of the symbol.
    //!
    //! The representation increments the reference count of the symbol.
    //! To correctly free the symbol, it has to passed to from_rep again.
    [[nodiscard]] static auto to_rep(SharedSymbol const &sym) -> uint64_t {
        sym.ref_.acquire();
        return Symbol::to_rep(sym.ref_);
    }
    //! Create a shared symbol from its representation.
    //!
    //! No reference counts are touched here.
    [[nodiscard]] static auto from_rep(uint64_t repr) -> SharedSymbol {
        auto ret = SharedSymbol();
        ret.ref_ = Symbol::from_rep(repr);
        return ret;
    }

    //! Compute the hash of the symbol.
    [[nodiscard]] auto hash() const -> size_t { return CppClingo::Util::value_hash(ref_); }

    //! Compare two symbols.
    friend auto compare(SharedSymbol const &a, SharedSymbol const &b) -> int { return compare(a.get(), b.get()); }

    //! Equality compare two symbols.
    friend auto operator==(SharedSymbol const &a, SharedSymbol const &b) -> bool { return a.get() == b.get(); }

    //! Equality compare two symbols.
    friend auto operator==(SharedSymbol const &a, Symbol const &b) -> bool { return a.get() == b; }

    //! Equality compare two symbols.
    friend auto operator==(Symbol const &a, SharedSymbol const &b) -> bool { return a == b.get(); }

    //! Less than compare two symbols.
    friend auto operator<=>(SharedSymbol const &a, SharedSymbol const &b) -> std::strong_ordering {
        return compare(a, b) <=> 0;
    }

    //! Less than compare two symbols.
    friend auto operator<=>(SharedSymbol const &a, Symbol const &b) -> std::strong_ordering {
        return compare(*a, b) <=> 0;
    }

    //! Less than compare two symbols.
    friend auto operator<=>(Symbol const &a, SharedSymbol const &b) -> std::strong_ordering {
        return compare(a, *b) <=> 0;
    }

  private:
    Symbol ref_ = Symbol::from_rep(0);
};

//! A span of symbols.
using SharedSymbolSpan = std::span<SharedSymbol const>;
//! A vector of symbols.
using SharedSymbolVec = std::vector<SharedSymbol>;

//! Convert a shared symbol pointer into a symbol pointer.
inline auto as_symbol_ptr(SharedSymbol const *ptr) -> Symbol const * {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<Symbol const *>(ptr);
}

//! Convert a shared symbol collection into a symbol span.
template <class T> inline auto as_symbol_span(T const &vec) -> SymbolSpan {
    return {as_symbol_ptr(vec.data()), vec.size()};
}

//! Convert a symbol pointer into a shared symbol pointer.
inline auto as_shared_symbol_ptr(Symbol const *ptr) -> SharedSymbol const * {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<SharedSymbol const *>(ptr);
}

//! Convert a symbol collection into a shared symbol span.
template <class T> inline auto as_shared_symbol_span(T const &vec) -> SharedSymbolSpan {
    return {as_shared_symbol_ptr(vec.data()), vec.size()};
}

//! Helper class to mark owned symbols.
class SymbolCollector {
  public:
    //! Mark a symbol and its descendants.
    void mark(Symbol const &sym);
    //! Mark a string.
    void mark(String const &str);

  private:
    std::vector<Symbol> stack_;
};

//! The number of symbol owners, kept symbols, and collected symbols of a
//! garbage collection.
using GCStats = std::tuple<size_t, size_t, size_t>;

//! Interface for classes owning references to symbols.
//!
//! Symbols are marked with the store locked on any thread that runs a
//! collection. Marking must not block, call back into user code, or use the
//! store.
class SymbolOwner {
  public:
    //! Destroy the symbol owner.
    virtual ~SymbolOwner() = default;
    //! Function called to mark all owned symbols.
    virtual void mark(SymbolCollector &gc) const = 0;
};

//! A store for symbols.
//!
//! Symbols are stored in a hash table ensuring that there is just one
//! representation for a symbol. Constants and numbers are stored directly in
//! the symbol.
class SymbolStore {
  public:
    //! Destroy the store and all symbols in it.
    virtual ~SymbolStore() noexcept = default;

    //! Construct a string.
    //!
    //! The string is stored as is.
    [[nodiscard]] auto string(std::string_view str) -> SharedString;

    //! Construct a static string.
    //!
    //! The string is kept alive until the store is destroyed. It should only
    //! be used for strings with few distinct values like file names.
    [[nodiscard]] auto static_string(std::string_view str) -> StaticString;

    //! Construct the supremum constant (<tt>\#sup</tt>).
    [[nodiscard]] static auto sup() noexcept -> Symbol;
    //! Construct the infimum constant (<tt>\#inf</tt>).
    [[nodiscard]] static auto inf() noexcept -> Symbol;
    //! Construct a quoted string.
    //
    //! A raw string is stored and quoted when the symbol is output.
    //! For example: <tt>"foo\nbar"</tt>.
    [[nodiscard]] static auto str(SharedString str) noexcept -> SharedSymbol;
    //! @copydoc str(SharedString)
    [[nodiscard]] static auto str(String str) noexcept -> SharedSymbol;
    //! Construct a number.
    [[nodiscard]] auto num(Number num) noexcept -> SharedSymbol;
    //! Construct a number.
    [[nodiscard]] static auto num(int32_t num) noexcept -> SharedSymbol;
    //! Construct a tuple.
    //!
    //! For example: <tt>(x,y)</tt>.
    [[nodiscard]] auto tup(SharedSymbolSpan args) -> SharedSymbol;
    //! @copydoc tup(SharedSymbolSpan)
    [[nodiscard]] auto tup(SymbolSpan args) -> SharedSymbol;
    //! Construct a function symbol.
    //!
    //! For example: <tt>f(x,y)</tt>.
    [[nodiscard]] auto fun(SharedString const &name, SharedSymbolSpan args, bool sign) -> SharedSymbol;
    //! @copydoc fun(SharedString const &, SharedSymbolSpan, bool)
    [[nodiscard]] auto fun(String name, SymbolSpan args, bool sign) -> SharedSymbol;

    // interface to create floating references

    //! Construct a string.
    //!
    //! The string is stored as is.
    [[nodiscard]] auto string_ref(std::string_view str) -> String;

    //! Construct a quoted string.
    //!
    //! A raw string is stored and quoted when the symbol is output.
    //! For example: <tt>"foo\nbar"</tt>.
    [[nodiscard]] static auto str_ref(String str) noexcept -> Symbol;
    //! Construct a number (e.g., <tt>42</tt>).
    [[nodiscard]] auto num_ref(Number num) noexcept -> Symbol;
    //! Construct a number.
    [[nodiscard]] static auto num_ref(int32_t num) noexcept -> Symbol {
        // NOTE: this corresponds to the representation of small numbers (see Symbol::small_num())
        return Symbol::from_rep(static_cast<uint64_t>(num) << SymbolRep::SMALL_NUM_SHIFT);
    }
    //! Construct a tuple.
    //!
    //! For example: <tt>(x,y)</tt>.
    [[nodiscard]] auto tup_ref(SymbolSpan args) -> Symbol;
    //! Construct a function symbol.
    //!
    //! For example: <tt>f(x,y)</tt>.
    [[nodiscard]] auto fun_ref(String name, SymbolSpan args, bool sign) -> Symbol;
    //! Find a tuple without constructing it.
    //!
    //! @return the tuple or std::nullopt if it does not exist in the store
    [[nodiscard]] auto tup_find(SymbolSpan args) -> std::optional<Symbol>;
    //! Find a function symbol without constructing it.
    //!
    //! @return the function symbol or std::nullopt if it does not exist in the store
    [[nodiscard]] auto fun_find(String name, SymbolSpan args, bool sign) -> std::optional<Symbol>;

    //! Block garbage collection.
    //!
    //! Block/unblock calls must be balanced and made by the same thread. No
    //! symbols should be accessed while a store is unblocked (if a call to gc
    //! is intended). Blocking never waits for a collection.
    //!
    //! Throws std::bad_alloc if the bookkeeping of blocks cannot grow; the
    //! store is unchanged then. Blocks must not be released after the
    //! thread's thread-local objects have been destroyed, i.e., not from the
    //! destructors of thread-local objects.
    void gc_block() { do_gc_block(); }
    //! Unblock garbage collection.
    //!
    //! Block/unblock calls must be balanced and made by the same thread. In
    //! the multi-threaded case, floating symbols must only be used while a
    //! store is blocked.
    //!
    //! If this releases the last block and a collection has been requested,
    //! the collection is run.
    void gc_unblock() noexcept { do_gc_unblock(); }
    //! Run a requested garbage collection if it is safe.
    //!
    //! If a collection has been requested and the calling thread holds the
    //! only block, which is its only block on this store, the collection is
    //! run. Otherwise, the call does nothing and never waits. The caller must
    //! only hold symbols that are referenced or marked by symbol owners.
    //!
    //! If clingo is built with CLINGO_GC_STRESS, a collection is run whenever
    //! the calling thread holds the only block.
    void gc_yield() { do_gc_yield(); }
    //! Configure automatic garbage collection.
    //!
    //! If the factor is positive, a collection is requested (see gc()) once
    //! the number of symbols created since the last collection (or this call)
    //! reaches the given factor times the number of symbols in the store
    //! after it, but at least the given minimum. A request that is already
    //! pending is kept. Since each collection takes time linear in
    //! the number of symbols, this bounds the time spent collecting to a
    //! constant factor of the time spent creating symbols. A factor of zero
    //! disables automatic collection, which is the default.
    //!
    //! Collections run when the last block is released or the only blocking
    //! thread yields, so symbols held across such points must be referenced or
    //! marked by symbol owners.
    void gc_configure(double factor, size_t minimum) { do_gc_configure(factor, minimum); }
    //! Add a symbol owner.
    void gc_add_owner(SymbolOwner const &owner) { do_gc_add_owner(owner); }
    //! Delete a symbol owner.
    void gc_del_owner(SymbolOwner const &owner) noexcept { do_gc_del_owner(owner); }
    //! Cleanup symbols.
    //!
    //! Symbols are kept if they are referenced, reachable from referenced
    //! symbols, or marked by symbol owners. If parameter shutdown is set, the
    //! collector tries to bulk delete symbols.
    //!
    //! The collection runs right away if no thread blocks garbage collection.
    //! Otherwise, it is requested and run later without bulk deletion: when
    //! the last block is released or when the only blocking thread yields.
    //! The call never waits and may be made while holding a block.
    //!
    //! Returns the number of symbol owners, the number of symbols kept, and
    //! the number of symbols collected, or std::nullopt if the collection has
    //! been requested.
    auto gc(bool shutdown) -> std::optional<GCStats> { return do_gc(shutdown, true); }
    //! Cleanup symbols if no thread blocks garbage collection.
    //!
    //! Like gc() but nothing is requested if the collection cannot run right
    //! away.
    auto gc_try(bool shutdown) -> std::optional<GCStats> { return do_gc(shutdown, false); }

  private:
    [[nodiscard]] virtual auto do_tup(SymbolSpan args, bool referenced) -> Symbol = 0;
    [[nodiscard]] virtual auto do_fun(String str, SymbolSpan args, bool sign, bool referenced) -> Symbol = 0;
    [[nodiscard]] virtual auto do_tup_find(SymbolSpan args) -> std::optional<Symbol> = 0;
    [[nodiscard]] virtual auto do_fun_find(String str, SymbolSpan args, bool sign) -> std::optional<Symbol> = 0;
    [[nodiscard]] virtual auto do_string(std::string_view str, bool referenced) -> String = 0;
    [[nodiscard]] virtual auto do_static_string(std::string_view str) -> String = 0;
    [[nodiscard]] virtual auto do_num(Number num, bool referenced) -> Symbol = 0;

    virtual void do_gc_block() = 0;
    virtual void do_gc_unblock() noexcept = 0;
    virtual void do_gc_yield() = 0;
    virtual void do_gc_configure(double factor, size_t minimum) = 0;
    virtual void do_gc_add_owner(SymbolOwner const &owner) = 0;
    virtual void do_gc_del_owner(SymbolOwner const &owner) noexcept = 0;
    virtual auto do_gc(bool shutdown, bool request) -> std::optional<GCStats> = 0;
};

//! A pointer to a symbol store.
using USymbolStore = std::unique_ptr<SymbolStore>;

//! Helper to block garbage collection.
class GCLock {
  public:
    //! Block garbage collection.
    //!
    //! Throws like SymbolStore::gc_block(), in which case nothing is blocked.
    explicit GCLock(SymbolStore &store) : store_{&store} { store_->gc_block(); }
    //! Unblock garbage collection.
    ~GCLock() { store_->gc_unblock(); }

  private:
    SymbolStore *store_;
};

//! Initialize the default symbol store.
//!
//! Fails if there is already a default one.
void init_default_symbol_store(USymbolStore store);

//! Get the default symbol store.
//!
//! If no symbol store has been set, a default one that is *not* thread-safe is
//! set up and returned.
auto default_symbol_store() -> SymbolStore &;

//! Construct a new symbol store.
//!
//! Optionally, a slotted allocator can be used, which usually speeds up
//! allocation and reduces memory use.
//!
//! Either a default store for single-threaded use or a locked one for
//! multi-threaded use can be created.
auto make_symbol_store(bool slotted, bool shared) -> USymbolStore;

//! Generator for auxiliary names.
class NameGen {
  public:
    //! Constructor taking a set of variables names.
    //!
    //! The generator ensures that there are no collisions with these names.
    NameGen(SymbolStore &store, StringSet names, char const *prefix)
        : store_{store}, names_{names.begin(), names.end()}, prefix_{prefix} {}
    //! Delete move/copy constructor.
    NameGen(NameGen &&) noexcept = delete;
    //! Initialize/reset the name generator.
    void init(StringSet names, char const *prefix) {
        num_ = 0;
        names_.insert(names.begin(), names.end());
        prefix_ = prefix;
    }
    //! Add a name returning true if it is not yet used.
    [[nodiscard]] auto add_name(String name) -> bool { return names_.emplace(name).second; }
    //! Generate a unique variable name.
    [[nodiscard]] auto new_name() -> String;
    //! Return the associated symbol store.
    [[nodiscard]] auto store() const -> SymbolStore & { return store_; }

  private:
    //! Symbol store to store strings.
    SymbolStore &store_;
    //! Taken variable names.
    SharedStringSet names_;
    //! The prefix of the generated names.
    char const *prefix_;
    //! Running number used to generate names.
    size_t num_ = 0;
};

//! @}

} // namespace CppClingo
