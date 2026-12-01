#pragma once

#include <clingo/util/hash.hh>

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace CppClingo::Util::Record {

//! @addtogroup util_record
//! @{

//! Helper to capture a value bound by an attribute.
template <auto T, auto C, class V> struct AttributeValue {
    //! The tag of the attribute.
    static constexpr auto tag = T;
    //! Whether the attribute is relevant for comparison.
    static constexpr auto compare = C;
    //! The type of the stored value.
    using Val = V;
    //! Construct a bound attribute.
    constexpr explicit AttributeValue(Val value) : val(std::forward<Val>(value)) {}
    //! The value of the attribute.
    Val val;
};

//! A named attribute.
template <auto T, bool C = true> struct AttributeName {
    //! The tag of the attribute.
    static constexpr auto tag = T;
    //! Whether the attribute is relevant for comparison.
    static constexpr auto compare = C;
    //! Helper to bind an attribute to a value.
    //!
    //! Like std::forward_as_tuple(), the bound attribute refers to the value,
    //! so binding a temporary is only valid within the same full expression,
    //! for example, as an argument of Base::update(). Member pointers are
    //! stored by value.
    // NOLINTNEXTLINE(cppcoreguidelines-c-copy-assignment-signature)
    template <class Val> constexpr auto operator=(Val &&val) const {
        if constexpr (std::is_member_pointer_v<std::decay_t<Val>>) {
            return AttributeValue<tag, compare, Val>{std::forward<Val>(val)};
        } else {
            return AttributeValue<tag, compare, Val &&>{std::forward<Val>(val)};
        }
    }
};

//! Storage for a single bound attribute keyed by its tag.
template <size_t Tag, class Attr> struct AttributeLeaf {
    //! The bound attribute.
    Attr attr;
};

//! The list of attributes of a record.
//!
//! This is a lightweight replacement for std::tuple. Attributes are looked up
//! by tag via overload resolution on the base classes, which requires tags to
//! be unique within a record.
template <class... Attrs> struct Attributes : AttributeLeaf<static_cast<size_t>(Attrs::tag), Attrs>... {
    //! Construct the attribute list from bound attributes.
    constexpr explicit Attributes(Attrs... attrs) : AttributeLeaf<static_cast<size_t>(Attrs::tag), Attrs>{attrs}... {}

    //! Get the tags of the attributes relevant for comparison.
    static constexpr auto comparison_tags() {
        constexpr auto n = (size_t{0} + ... + (Attrs::compare ? 1 : 0));
        auto tags = std::array<size_t, n>{};
        [[maybe_unused]] auto i = size_t{0};
        ((Attrs::compare ? (tags[i++] = static_cast<size_t>(Attrs::tag), 0) : 0), ...);
        return tags;
    }
};

//! Get the attribute with the given tag.
template <size_t Tag, class Attr> constexpr auto get_attribute(AttributeLeaf<Tag, Attr> const &leaf) -> Attr const & {
    return leaf.attr;
}

//! Check if an argument is valid.
template <class Arg, class... Attrs>
constexpr auto is_valid_argument([[maybe_unused]] Attributes<Attrs...> const &attrs) -> bool {
    return ((std::remove_cvref_t<Arg>::tag == Attrs::tag) || ...);
}

//! Check if all arguments have distinct tags.
template <class... Args> constexpr auto check_unique_arguments() -> bool {
    auto tags = std::array<size_t, sizeof...(Args)>{static_cast<size_t>(std::remove_cvref_t<Args>::tag)...};
    for (auto it = tags.begin(); it != tags.end(); ++it) {
        if (std::find(std::next(it), tags.end(), *it) != tags.end()) {
            return false;
        }
    }
    return true;
}

//! Concept requiring valid arguments with distinct tags.
template <class Rec, class... Args>
concept ValidArguments = (is_valid_argument<Args>(Rec::attributes()) && ...) && check_unique_arguments<Args...>();

//! Select the value with the given tag from the record if there are no arguments left.
template <auto tag, bool Opt, class Rec> auto select_value(Rec const &rec) -> decltype(auto) {
    return rec.template get_value<tag>();
}

//! Select the argument with the given tag among the given arguments.
//!
//! If Opt is true, the arguments are supposed to be wrapped in optionals
//! (or similar types providing has_value() and value()). If the argument is
//! not found or not engaged, it is taken from the given record.
template <auto tag, bool Opt, class Rec, class Arg, class... Args>
auto select_value(Rec const &rec, Arg &arg, Args &...args) -> decltype(auto) {
    if constexpr (tag == Arg::tag) {
        if constexpr (Opt) {
            using M = std::decay_t<decltype(rec.template get_value<tag>())>;
            // NOTE: parentheses because M might have an initializer list constructor
            return arg.val.has_value() ? M(std::forward<typename Arg::Val>(arg.val).value())
                                       : M(rec.template get_value<tag>());
        } else {
            return std::forward<typename Arg::Val>(arg.val);
        }
    } else {
        return select_value<tag, Opt>(rec, args...);
    }
}

//! Update a record by returning a copy with the given arguments updated.
//!
//! Without arguments, this is a copy of the record. If Opt is true, the arguments are supposed to be wrapped in
//! optionals. If the argument is not engaged, it is taken from the given record.
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward)
template <bool Opt = false, typename Rec, typename... Args> auto update_record(Rec const &x, Args &&...args) -> Rec {
    return [&]<class... Attrs>([[maybe_unused]] Attributes<Attrs...> const &attrs) {
        return Rec{select_value<Attrs::tag, Opt>(x, args...)...};
    }(Rec::attributes());
}

//! Rewrite a record by returning a copy with the given arguments updated.
//!
//! Requires that arguments are passed as optionals (or similar).
//! At least one argument has to be engaged to produce a result, so there is
//! no result without arguments.
template <class Rec, class... Args> auto rewrite_record(Rec const &x, Args &&...args) -> std::optional<Rec> {
    if ((!args.val.has_value() && ...)) {
        return std::nullopt;
    }
    return update_record<true>(x, std::forward<Args>(args)...);
}

//! Get an index sequence containing the tags of the attributes of the record relevant for comparison.
template <class Rec> [[nodiscard]] constexpr auto comparison_sequence() {
    constexpr auto tags = decltype(Rec::attributes())::comparison_tags();
    return [&]<size_t... I>(std::index_sequence<I...>) {
        return std::index_sequence<tags[I]...>{};
    }(std::make_index_sequence<tags.size()>{});
}

namespace Comp {

//! Compare spans by value.
template <class T, size_t E> auto operator==(std::span<T, E> const &a, std::span<T, E> const &b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end());
}

//! Compare spans by value.
template <class T, size_t E> auto operator<=>(std::span<T, E> const &a, std::span<T, E> const &b) {
    return std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end());
}

//! Helper to compare record attributes.
template <class Base, auto... Tags>
[[nodiscard]] auto compare([[maybe_unused]] Base const &a, [[maybe_unused]] Base const &b) -> std::strong_ordering {
    auto comp = std::strong_ordering::equal;
    static_cast<void>(((comp = a.template get_value<Tags>() <=> b.template get_value<Tags>(), comp != 0) || ...));
    return comp;
}

//! Helper to compare record attributes.
template <class Base, auto... Tags> [[nodiscard]] auto equal(Base const &a, Base const &b) -> bool {
    return ((a.template get_value<Tags>() == b.template get_value<Tags>()) && ...);
}

} // namespace Comp

//! Record base class to enable keyword argument based record updates.
//!
//! Also generates convenient functions and enables meta programming involving the named attributes of the record.
template <class Rec> class Base {
  public:
    //! Get the attribute with the given tag.
    template <auto tag> [[nodiscard]] auto get_value() const -> decltype(auto) {
        static constexpr auto mem = get_attribute<static_cast<size_t>(tag)>(Rec::attributes()).val;
        if constexpr (std::is_member_function_pointer_v<decltype(mem)>) {
            return (static_cast<Rec const *>(this)->*mem)();
        } else {
            return static_cast<Rec const *>(this)->*mem;
        }
    }
    //! See update_record().
    template <class... Args>
        requires ValidArguments<Rec, Args...>
    [[nodiscard]] auto update(Args &&...args) const {
        return update_record(*static_cast<Rec const *>(this), std::forward<Args>(args)...);
    }
    //! See rewrite_record().
    template <class... Args>
        requires ValidArguments<Rec, Args...>
    [[nodiscard]] auto rewrite(Args &&...args) const {
        return rewrite_record(*static_cast<Rec const *>(this), std::forward<Args>(args)...);
    }

    //! Check if two records are equal.
    [[nodiscard]] auto equal(Base const &other) const -> bool {
        return [&]<auto... Tags>(std::index_sequence<Tags...>) {
            return Comp::equal<Base, Tags...>(*this, other);
        }(comparison_sequence<Rec>());
    }
    //! Compare two records.
    [[nodiscard]] auto compare(Base const &other) const -> std::strong_ordering {
        return [&]<auto... Tags>(std::index_sequence<Tags...>) {
            return Comp::compare<Base, Tags...>(*this, other);
        }(comparison_sequence<Rec>());
    }
    //! Compute the hash of the record.
    [[nodiscard]] auto hash() const -> size_t {
        return [&]<auto... Tags>(std::index_sequence<Tags...>) {
            return value_hash_combine(get_value<Tags>()...);
        }(comparison_sequence<Rec>());
    }
};

//! @}

} // namespace CppClingo::Util::Record
