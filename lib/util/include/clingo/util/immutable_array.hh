#pragma once

#include <clingo/util/hash.hh>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace CppClingo::Util {

//! @addtogroup util_immutable
//! @{

//! An immutable array with efficient copying.
//!
//! The reference count, the size, and the elements are stored in a single
//! allocation and empty arrays do not allocate. Arrays are best constructed
//! from a reused scratch vector or another range of known size. As for
//! immutable_value, the reference count is atomic.
template <typename T> class immutable_array {
  public:
    //! The value type.
    using value_type = T;
    //! The reference type.
    using const_reference = T const &;
    //! The unsigned size type.
    using size_type = std::size_t;
    //! The signed size type.
    using difference_type = std::ptrdiff_t;
    //! The pointer type.
    using const_pointer = T const *;
    //! The const iterator type.
    using const_iterator = T const *;

    //! Construct an empty array.
    constexpr immutable_array() noexcept = default;

    //! Construct array copying values from the given span.
    immutable_array(std::span<T> span) // NOLINT
        : immutable_array(span.begin(), span.end()) {}

    //! Construct array copying values from the given span.
    immutable_array(std::span<T const> span) // NOLINT
        : immutable_array(span.begin(), span.end()) {}

    //! Construct array moving the values of the given vector.
    immutable_array(std::vector<T> &&vec) // NOLINT
        : immutable_array(std::make_move_iterator(vec.begin()), std::make_move_iterator(vec.end())) {}

    //! Construct array copying from the given vector.
    immutable_array(std::vector<T> const &vec) // NOLINT
        : immutable_array(vec.begin(), vec.end()) {}

    //! Construct array coping from the given initializer list.
    immutable_array(std::initializer_list<T> init) // NOLINT
        : immutable_array(init.begin(), init.end()) {}

    //! Construct array coping from the given iterator range.
    template <std::forward_iterator It>
    immutable_array(It first, It last)
        : immutable_array(first, last, [](auto &&x) -> decltype(auto) { return std::forward<decltype(x)>(x); }) {}

    //! Construct array converting the values of the given iterator range.
    template <std::forward_iterator It, class Conv> immutable_array(It first, It last, Conv conv) {
        init_(first, static_cast<size_type>(std::distance(first, last)), conv);
    }

#ifdef __clang_analyzer__
    immutable_array(immutable_array const &other) noexcept = default;
    immutable_array(immutable_array &&other) noexcept = default;
    auto operator=(immutable_array const &other) noexcept -> immutable_array & = default;
    auto operator=(immutable_array &&other) noexcept -> immutable_array & = default;
    ~immutable_array() noexcept = default;
#else
    //! Copy construct the array.
    immutable_array(immutable_array const &other) noexcept : data_{other.data_} { inc_(); }

    //! Move construct the array.
    immutable_array(immutable_array &&other) noexcept : data_{std::exchange(other.data_, nullptr)} {}

    //! Copy assign the array.
    // NOLINTNEXTLINE(bugprone-unhandled-self-assignment)
    auto operator=(immutable_array const &other) noexcept -> immutable_array & {
        other.inc_();
        dec_();
        data_ = other.data_;
        return *this;
    }

    //! Move assign the array.
    auto operator=(immutable_array &&other) noexcept -> immutable_array & {
        if (this != &other) {
            dec_();
            data_ = std::exchange(other.data_, nullptr);
        }
        return *this;
    }

    //! Destroy the array.
    ~immutable_array() noexcept { dec_(); }
#endif

    //! Get the element at the given index.
    //!
    //! Throws in case the index is to large.
    [[nodiscard]] auto at(size_type pos) const -> const_reference {
        if (pos >= size()) {
            throw std::out_of_range("");
        }
        return operator[](pos);
    }

    //! Get the element at the given index.
    auto operator[](size_type pos) const -> const_reference {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        return data()[pos];
    }

    //! Get a reference to the first element.
    [[nodiscard]] auto front() const -> const_reference { return *data(); }

    //! Get a reference to the last element.
    [[nodiscard]] auto back() const -> const_reference { return operator[](size() - 1); }

    //! Get a pointer to the undelying data.
    //!
    //! The pointer is null if the array is empty.
    [[nodiscard]] auto data() const noexcept -> T const * {
#ifdef __clang_analyzer__
        return data_ ? data_->data() : nullptr;
#else
        return data_ != nullptr ? elems_(data_) : nullptr;
#endif
    }

    //! Get an iterator pointing to the beginning of the array.
    [[nodiscard]] auto begin() const noexcept -> const_iterator { return data(); }

    //! Get an iterator pointing to the end of the array.
    [[nodiscard]] auto end() const noexcept -> const_iterator {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        return data() + size();
    }

    //! Check if the array is empty.
    [[nodiscard]] auto empty() const noexcept -> bool { return data_ == nullptr; }

    //! Get the size of the array.
    [[nodiscard]] auto size() const noexcept -> size_type { return data_ != nullptr ? data_->size() : 0; }

    //! Swap two immutable arrays.
    void swap(immutable_array &other) noexcept { std::swap(other.data_, data_); }

    //! Compare two arrays.
    friend auto operator==(immutable_array const &lhs, immutable_array const &rhs) -> bool {
        return std::ranges::equal(lhs, rhs);
    }

    //! Compare two arrays lexicographically.
    friend auto operator<=>(immutable_array const &lhs, immutable_array const &rhs) {
        return std::lexicographical_compare_three_way(lhs.begin(), lhs.end(), rhs.begin(), rhs.end());
    }

  private:
#ifdef __clang_analyzer__
    // NOTE: the analyzer does not understand the reference counting below
    template <class It, class Conv> void init_(It first, size_type n, Conv &conv) {
        if (n > 0) {
            auto vec = std::vector<T>{};
            vec.reserve(n);
            for (size_type i = 0; i < n; ++i, ++first) {
                vec.emplace_back(conv(*first));
            }
            data_ = std::make_shared<std::vector<T> const>(std::move(vec));
        }
    }

    std::shared_ptr<std::vector<T> const> data_;
#else
    //! The header of an allocation, which is followed by the elements.
    struct header {
        std::atomic<size_type> refs;
        size_type count;
        [[nodiscard]] auto size() const noexcept -> size_type { return count; }
    };

    // NOTE: functions instead of constants to support incomplete element types
    static constexpr auto offset_() noexcept -> size_type {
        return (sizeof(header) + alignof(T) - 1) / alignof(T) * alignof(T);
    }
    static constexpr auto align_() noexcept -> std::align_val_t {
        return std::align_val_t{std::max(alignof(header), alignof(T))};
    }

    static auto elems_(header *data) noexcept -> T * {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-pro-bounds-pointer-arithmetic)
        return reinterpret_cast<T *>(reinterpret_cast<std::byte *>(data) + offset_());
    }

    static void destroy_(header *data) noexcept {
        std::destroy_n(elems_(data), data->count);
        std::destroy_at(data);
        ::operator delete(data, align_());
    }

    template <class It, class Conv> void init_(It first, size_type n, Conv &conv) {
        if (n == 0) {
            return;
        }
        auto *data = ::new (::operator new(offset_() + (n * sizeof(T)), align_())) header{.refs = 1, .count = 0};
        auto *elems = elems_(data);
        try {
            for (; data->count < n; ++data->count, ++first) {
                // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                std::construct_at(elems + data->count, conv(*first));
            }
        } catch (...) {
            destroy_(data);
            throw;
        }
        data_ = data;
    }

    void inc_() const noexcept {
        if (data_ != nullptr) {
            data_->refs.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void dec_() noexcept {
        if (data_ != nullptr) {
            // NOTE: see immutable_value::dec_
            if (data_->refs.load(std::memory_order_acquire) == 1 ||
                data_->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                destroy_(data_);
            }
            data_ = nullptr;
        }
    }

    header *data_ = nullptr;
#endif
};

//! Decduction guide to construct an immutable array from an iterator range.
template <class It> immutable_array(It, It) -> immutable_array<typename std::iterator_traits<It>::value_type>;

//! Swap two immutable arrays.
template <class T> void swap(immutable_array<T> &lhs, immutable_array<T> &rhs) noexcept {
    lhs.swap(rhs);
}

//! Construct an immutable array from the given elements.
//!
//! (Avoids useless copies in initializer lists).
template <class T, class... Ts> auto make_immutable_array(Ts &&...args) -> immutable_array<T> {
    std::vector<T> res;
    res.reserve(sizeof...(Ts));
    (res.emplace_back(std::forward<Ts>(args)), ...);
    return immutable_array(std::move(res));
}

//! Compute the hash of an immutable array.
//!
//! @related immutable_array
template <class T> auto value_hash(immutable_array<T> const &x) -> size_t {
    return value_hash_range(x);
}

//! @}

} // namespace CppClingo::Util
