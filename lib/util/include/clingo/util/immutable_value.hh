#pragma once

#include <clingo/util/hash.hh>

#include <atomic>
#include <compare>
#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

#ifdef __clang_analyzer__
#include <memory>
#endif

namespace CppClingo::Util {

//! @addtogroup util_immutable
//! @{

//! An immutable value implementation.
//!
//! It is a lighter alternative to std::shared_ptr: the reference count is
//! stored with the value and there are no weak references. The reference
//! count is atomic, so values can be copied and released concurrently.
template <typename T> class immutable_value {
  public:
    //! The type of the stored pointer.
    using element_type = T;

    //! Construct a null pointer.
    constexpr immutable_value() noexcept = default;

    //! Explicitly construct a null pointer.
    constexpr immutable_value(std::nullptr_t) noexcept // NOLINT
    {}

    //! Construct a value.
    // NOLINTNEXTLINE(bugprone-forwarding-reference-overload)
    template <class U>
        requires(!std::same_as<std::remove_cvref_t<U>, immutable_value> && std::constructible_from<T, U>)
    immutable_value(U &&value) // NOLINT
        : immutable_value{std::in_place, std::forward<U>(value)} {}

#ifdef __clang_analyzer__
    template <class... Args>
    // NOLINTNEXTLINE
    immutable_value([[maybe_unused]] std::in_place_t tag, Args &&...args)
        : data_{std::make_shared<T>(std::forward<Args>(args)...)} {}
    immutable_value(immutable_value const &other) noexcept = default;
    immutable_value(immutable_value &&other) noexcept = default;
    auto operator=(immutable_value const &other) noexcept -> immutable_value & = default;
    auto operator=(immutable_value &&other) noexcept -> immutable_value & = default;
    ~immutable_value() noexcept = default;
#else
    //! Construct a value in place.
    template <class... Args>
    immutable_value([[maybe_unused]] std::in_place_t tag, Args &&...args)
        : data_{new data_type(std::forward<Args>(args)...)} {}

    //! Copy an immutable value.
    immutable_value(immutable_value const &other) noexcept : data_{other.data_} { inc_(); }

    //! Move construct an immutable value.
    immutable_value(immutable_value &&other) noexcept : data_{std::exchange(other.data_, nullptr)} {}

    //! Copy assign an immutable value.
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment)
    auto operator=(immutable_value const &other) noexcept -> immutable_value & {
        other.inc_();
        dec_();
        data_ = other.data_;
        return *this;
    }

    //! Move assign an immutable value.
    auto operator=(immutable_value &&other) noexcept -> immutable_value & {
        if (this != &other) {
            dec_();
            data_ = std::exchange(other.data_, nullptr);
        }
        return *this;
    }

    //! Decrement reference count and delete contained pointer if zero.
    ~immutable_value() noexcept { dec_(); }
#endif

    //! Check if the value is engaged.
    [[nodiscard]] auto has_value() const noexcept -> bool { return data_ != nullptr; }

    //! Check if the value is engaged.
    [[nodiscard]] explicit operator bool() const noexcept { return has_value(); }

    //! Get the value.
    [[nodiscard]] auto get() const noexcept -> element_type const & {
#ifdef __clang_analyzer__
        return *data_;
#else
        return data_->value;
#endif
    }

    //! Get the value.
    [[nodiscard]] auto operator*() const noexcept -> element_type const & { return get(); }

    //! Get the member of pointer.
    auto operator->() const noexcept -> element_type const * { return &get(); }

    //! Conversion operator.
    [[nodiscard]] operator T const &() const noexcept // NOLINT
    {
        return get();
    }

  private:
#ifdef __clang_analyzer__
    std::shared_ptr<T> data_;
#else
    struct data_type {
        template <class... Args> data_type(Args &&...args) : value(std::forward<Args>(args)...) {}
        std::atomic<size_t> refs = 1;
        element_type value;
    };

    void inc_() const noexcept {
        if (data_ != nullptr) {
            data_->refs.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void dec_() noexcept {
        if (data_ != nullptr) {
            // NOTE: a sole owner can delete without an atomic decrement
            // because no other thread can hold a reference to copy
            if (data_->refs.load(std::memory_order_acquire) == 1 ||
                data_->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                delete data_;
            }
            data_ = nullptr;
        }
    }

    data_type *data_ = nullptr;
#endif
};

//! Construct an immutable value.
template <typename U, typename... Args> auto make_immutable(Args &&...args) -> immutable_value<U> {
    static_assert(std::is_constructible_v<U, Args...>);
    return immutable_value<U>{std::in_place, std::forward<Args>(args)...};
}

//! Compare two immutable values.
//!
//! As for std::optional, two empty values are equal and an empty value is
//! not equal to an engaged one.
//!
//! @related immutable_value
template <class X, class Y>
[[nodiscard]] auto operator==(const immutable_value<X> &lhs, const immutable_value<Y> &rhs) -> bool {
    if (lhs && rhs) {
        return *lhs == *rhs;
    }
    return lhs.has_value() == rhs.has_value();
}

//! Compare two immutable values.
//!
//! As for std::optional, an empty value is smaller than an engaged one.
//!
//! @related immutable_value
template <class X, class Y>
[[nodiscard]] auto operator<=>(const immutable_value<X> &lhs, const immutable_value<Y> &rhs)
    -> std::compare_three_way_result_t<X, Y> {
    if (lhs && rhs) {
        return *lhs <=> *rhs;
    }
    return lhs.has_value() <=> rhs.has_value();
}

//! Compute the hash of an immutable value.
//!
//! @related immutable_value
template <class T> auto value_hash(immutable_value<T> const &x) -> size_t {
    if (x) {
        return value_hash(*x);
    }
    return 0;
}

//! @}

} // namespace CppClingo::Util
