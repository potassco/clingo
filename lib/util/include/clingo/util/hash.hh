#pragma once

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <numeric>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace CppClingo::Util {

//! @addtogroup util_hash
//! @{

namespace Detail {

//! Types providing their own hash function.
template <class T>
concept has_hash = requires(T const &x) {
    { x.hash() } -> std::convertible_to<size_t>;
};

//! Contiguous ranges hashed and compared element-wise.
//!
//! Strings are excluded because they are hashed as a whole.
template <class T>
concept value_range = std::ranges::contiguous_range<T const> && std::ranges::sized_range<T const> && !has_hash<T> &&
                      !std::convertible_to<T const &, std::string_view>;

//! Pointer-like types hashed and compared via the value they point to.
//!
//! This covers pointers, optionals, and smart pointers.
template <class T>
concept value_pointer = !has_hash<T> && !std::ranges::range<T> && requires(T const &x) {
    static_cast<bool>(x);
    *x;
};

} // namespace Detail

//! Mix the bits of the given hash.
//!
//! This should be applied to poorly distributed hashes, like the ones
//! std::hash computes for integers and pointers.
inline auto hash_mix(size_t h) -> size_t;

//! Combine the given hashes.
template <class... T> auto hash_combine(T... a) -> size_t;

//! Compute a hash using the hash() member function or std::hash.
template <class T> auto value_hash(T const &x) -> size_t;

//! Compute the hash of the value a pointer-like object points to.
//!
//! Empty objects have hash zero.
template <Detail::value_pointer T> auto value_hash(T const &x) -> size_t;

//! Compute hash for reference_wrapper.
template <class T> auto value_hash(std::reference_wrapper<T> const &x) -> size_t;

//! Compute the hash of a pair.
template <class T, class U> auto value_hash(std::pair<T, U> const &x) -> size_t;

//! Compute the hash of a tuple.
template <class... T> auto value_hash(std::tuple<T...> const &x) -> size_t;

//! Compute the hash of a variant.
template <class... T> auto value_hash(std::variant<T...> const &x) -> size_t;

//! Compute the hash of a contiguous range of elements.
template <Detail::value_range T> auto value_hash(T const &x) -> size_t;

//! Compute the hash of a string.
auto value_hash(char const *x) -> size_t;

//! Compute the hash of a string.
auto value_hash(std::string_view const &x) -> size_t;

//! Compute the hash of a string.
auto value_hash(std::string const &x) -> size_t;

//! Compute and combine the hashes of the given values.
template <class... T> auto value_hash_combine(T const &...x) -> size_t;

//! Hash function object using value_hash.
struct value_hasher {
    //! Compute the hash of the given value.
    template <class T> auto operator()(T const &x) const -> size_t { return value_hash(x); }
};

//! Comparison function object matching value_hash.
//!
//! Pointer-like objects and the elements of ranges, pairs, tuples, and
//! variants are compared by value.
struct value_equal_to {
    //! Mark the comparison operator as transparent.
    using is_transparent = void;

    //! Basic comparison.
    template <class T, class U> auto operator()(T const &a, U const &b) const -> bool { return a == b; }
    //! Compare c-strings by value.
    auto operator()(char const *a, char const *b) const -> bool { return std::strcmp(a, b) == 0; }
    //! Compare reference wrappers by value.
    template <class T, class U>
    auto operator()(std::reference_wrapper<T> const &a, std::reference_wrapper<U> const &b) const -> bool {
        return operator()(a.get(), b.get());
    }
    //! Compare pointer-like objects by the values they point to.
    template <Detail::value_pointer T, Detail::value_pointer U> auto operator()(T const &a, U const &b) const -> bool {
        if constexpr (std::is_pointer_v<T> && std::is_pointer_v<U>) {
            if (a == b) {
                return true;
            }
        }
        if (!a || !b) {
            return !a && !b;
        }
        return operator()(*a, *b);
    }
    //! Compare pairs by value.
    template <class T, class U, class V, class W>
    auto operator()(std::pair<T, U> const &a, std::pair<V, W> const &b) const -> bool {
        return operator()(a.first, b.first) && operator()(a.second, b.second);
    }
    //! Compare tuples by value.
    template <class... T, class... U>
    auto operator()(std::tuple<T...> const &a, std::tuple<U...> const &b) const -> bool {
        static_assert(sizeof...(T) == sizeof...(U));
        return [&, this]<size_t... I>([[maybe_unused]] std::index_sequence<I...> seq) {
            return (this->operator()(std::get<I>(a), std::get<I>(b)) && ...);
        }(std::index_sequence_for<T...>());
    }
    //! Compare variants by value.
    template <class... T, class... U>
    auto operator()(std::variant<T...> const &a, std::variant<U...> const &b) const -> bool {
        static_assert(sizeof...(T) == sizeof...(U));
        auto i = a.index();
        return i == b.index() && [&, this]<size_t... I>([[maybe_unused]] std::index_sequence<I...> seq) {
            return ((i == I && this->operator()(std::get<I>(a), std::get<I>(b))) || ...);
        }(std::index_sequence_for<T...>());
    }
    //! Compare contiguous ranges element-wise.
    template <Detail::value_range T, Detail::value_range U> auto operator()(T const &a, U const &b) const -> bool {
        return std::ranges::equal(a, b, *this);
    }
};

//! Hasher for arrays of dynamic but fixed size.
//!
//! The size must be given upon construction.
class array_hash {
  public:
    //! Initialize with the given size.
    explicit array_hash(size_t size) : size_{size} {}
    //! Get the hash of the array.
    template <class T> auto operator()(T const *arr) const -> size_t { return value_hash(std::span{arr, size_}); }

  private:
    size_t size_;
};

//! Comparison operator for arrays of dynamic but fixed size.
//!
//! The size must be given upon construction.
class array_equal_to {
  public:
    //! Initialize with the given size.
    explicit array_equal_to(size_t size) : size_{size} {}
    //! Compare two arrays.
    template <class T> auto operator()(T const *a, T const *b) const -> bool {
        return value_equal_to{}(std::span{a, size_}, std::span{b, size_});
    }

  private:
    size_t size_;
};

// Implementation of value_hash

namespace Detail {

inline auto hash_combine() -> size_t {
    return 0;
}

inline auto hash_combine(size_t a) -> size_t {
    return a;
}

inline auto hash_combine(size_t seed, size_t h) -> size_t {
    // NOTE: This is the block step of MurmurHash3. The new hash is mixed
    // before it is added to the seed, so that also poorly distributed hashes
    // affect all bits of the result.
    // NOLINTBEGIN
    if constexpr (sizeof(size_t) == sizeof(uint64_t)) {
        h *= 0x87c37b91114253d5;
        h = std::rotl(h, 31);
        h *= 0x4cf5ad432745937f;
        seed ^= h;
        seed = std::rotl(seed, 27);
        seed = (seed * 5) + 0x52dce729;
    } else {
        h *= 0xcc9e2d51;
        h = std::rotl(h, 15);
        h *= 0x1b873593;
        seed ^= h;
        seed = std::rotl(seed, 13);
        seed = (seed * 5) + 0xe6546b64;
    }
    return seed;
    // NOLINTEND
}

template <class... T> auto hash_combine(size_t a, size_t b, T... c) -> size_t {
    return hash_combine(hash_combine(a, b), c...);
}

} // namespace Detail

inline auto hash_mix(size_t h) -> size_t {
    // NOTE: This is the finalization step of MurmurHash3 (fmix64 and fmix32),
    // which makes every input bit affect every output bit.
    // NOLINTBEGIN
    if constexpr (sizeof(size_t) == sizeof(uint64_t)) {
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccd;
        h ^= h >> 33;
        h *= 0xc4ceb9fe1a85ec53;
        h ^= h >> 33;
    } else {
        h ^= h >> 16;
        h *= 0x85ebca6b;
        h ^= h >> 13;
        h *= 0xc2b2ae35;
        h ^= h >> 16;
    }
    return h;
    // NOLINTEND
}

template <class... T> auto hash_combine(T... a) -> size_t {
    return Detail::hash_combine(a...);
}

template <class T> auto value_hash(T const &x) -> size_t {
    if constexpr (requires { x.hash(); }) {
        return x.hash();
    } else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
        return hash_mix(std::hash<T>{}(x));
    } else {
        return std::hash<T>{}(x);
    }
}

template <Detail::value_pointer T> auto value_hash(T const &x) -> size_t {
    if (x) {
        return value_hash(*x);
    }
    return 0;
}

template <class T> auto value_hash(std::reference_wrapper<T> const &x) -> size_t {
    return value_hash(x.get());
}

template <class T, class U> auto value_hash(std::pair<T, U> const &x) -> size_t {
    return hash_combine(value_hash(x.first), value_hash(x.second));
}

template <class... T> auto value_hash(std::tuple<T...> const &x) -> size_t {
    return [&x]<size_t... Indices>([[maybe_unused]] std::index_sequence<Indices...> indices) -> size_t {
        return hash_combine(value_hash(std::get<Indices>(x))...);
    }(std::index_sequence_for<T...>{});
}

template <class... T> auto value_hash(std::variant<T...> const &x) -> size_t {
    // NOTE: the index distinguishes the alternatives and is much cheaper to hash than their type_info
    return hash_combine(value_hash(x.index()), std::visit([](auto &&arg) { return value_hash(arg); }, x));
}

template <Detail::value_range T> auto value_hash(T const &x) -> size_t {
    auto span = std::span{std::ranges::data(x), std::ranges::size(x)};
    // NOLINTBEGIN(readability-magic-numbers)
    // note: we unroll the loop for small sizes, this compiles very well and leads to noticable speedups
    // length 8 should cover typical sizes for argument tuples etc. in clingo
    auto small = [span]<size_t... n>(std::index_sequence<n...>) { return Util::hash_combine(value_hash(span[n])...); };
    switch (span.size()) {
        case 0:
            return small(std::make_index_sequence<0>());
        case 1:
            return small(std::make_index_sequence<1>());
        case 2:
            return small(std::make_index_sequence<2>());
        case 3:
            return small(std::make_index_sequence<3>());
        case 4:
            return small(std::make_index_sequence<4>());
        case 5:
            return small(std::make_index_sequence<5>());
        case 6:
            return small(std::make_index_sequence<6>());
        case 7:
            return small(std::make_index_sequence<7>());
        case 8:
            return small(std::make_index_sequence<8>());
        default:
            return std::accumulate(span.begin() + 1, span.end(), value_hash(span.front()),
                                   [](size_t seed, auto const &y) { return Util::hash_combine(seed, value_hash(y)); });
    }
    // NOLINTEND(readability-magic-numbers)
}

template <class... T> auto value_hash_combine(T const &...x) -> size_t {
    return hash_combine(value_hash(x)...);
}

inline auto value_hash(char const *x) -> size_t {
    return std::hash<std::string_view>{}(x);
}

inline auto value_hash(std::string_view const &x) -> size_t {
    return std::hash<std::string_view>{}(x);
}

inline auto value_hash(std::string const &x) -> size_t {
    return std::hash<std::string_view>{}(x);
}

//! The default neighborhood size of hash tables.
//!
//! Storing hashes requires a neighborhood size of at most 30. Then the
//! neighborhood bitmap and the hash fit into the space of a 64bit bitmap.
inline constexpr unsigned int default_neighborhood_size = 30;

//! @}

} // namespace CppClingo::Util
