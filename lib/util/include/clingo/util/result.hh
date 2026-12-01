#pragma once

#include <clingo/util/algorithm.hh>

#include <cassert>
#include <concepts>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace CppClingo::Util {

//! @addtogroup util_result
//! @{

//! The result of a simplification.
//!
//! The result consists of a state resulting from simplification
//! together with an optional value in case the expression has changed.
template <class E, class S = bool> struct ResultState {
    //! Construct from state and value.
    ResultState(S state = S{}, std::optional<E> value = std::nullopt) // NOLINT
        : state{std::move(state)}, value{std::move(value)} {}
    //! Construct from compatible result state.
    template <class F>
    // NOLINTNEXTLINE
    ResultState(ResultState<F, S> const &res) : state{res.state}, value{res.value} {}
    //! Construct from compatible result state.
    template <class F>
    // NOLINTNEXTLINE
    ResultState(ResultState<F, S> &&res) : state{std::move(res.state)}, value{std::move(res.value)} {}

    //! A truth value or state.
    S state = S{};
    //! An optional rewritten expression.
    std::optional<E> value = std::nullopt;
};

//! Helper to update a sequence of elements copying it only on change.
//!
//! The helper keeps a cursor into the source sequence. Each source element
//! has to be handled by exactly one of keep(), update(), replace(), or
//! remove() in order (or all remaining ones by keep_all() or replace_all()).
//! Fresh elements can be added in between with append() and extend(). The
//! source is only copied once the first change happens.
//!
//! The source is accessed via a span, so it has to outlive the helper.
template <class T> class ResultVec {
  public:
    //! The value type.
    using ValueType = T;
    //! A span of values.
    using Span = std::span<ValueType const>;
    //! A vector of values.
    using Vector = std::vector<ValueType>;

    //! Construct a result vec to track changes to the given source.
    //!
    //! The source can be any contiguous range of values. It has to be a
    //! borrowed range (an lvalue or a view like a span) because only a view of
    //! it is stored.
    template <class R>
        requires std::ranges::contiguous_range<R> && std::ranges::sized_range<R> && std::ranges::borrowed_range<R> &&
                     std::same_as<std::ranges::range_value_t<R>, ValueType>
    // NOTE: parentheses because spans get an initializer list constructor with C++26
    explicit ResultVec(R &&source) : source_(std::forward<R>(source)), current_{source_.begin()} {}

    //! Get current element.
    [[nodiscard]] auto current() const -> ValueType const & { return *current_; }

    //! Keep the current element.
    void keep() {
        assert(!complete());
        if (result_) {
            result_->emplace_back(*current_);
        }
        ++current_;
    }
    //! Keep all elements.
    void keep_all() {
        if (result_) {
            result_->insert(result_->end(), current_, source_.end());
        }
        current_ = source_.end();
    }
    //! Remove the current element.
    void remove() {
        assert(!complete());
        if (!result_) {
            result_ = Util::copy_prefix(source_, std::distance(source_.begin(), current_));
        }
        ++current_;
    }
    //! Replace the current element.
    template <class... Args> void replace(Args &&...args) {
        assert(!complete());
        if (!result_) {
            result_ = Util::copy_prefix(source_, std::distance(source_.begin(), current_));
        }
        result_->emplace_back(std::forward<Args>(args)...);
        ++current_;
    }
    //! Update the current alement given the optional value.
    void update(std::optional<ValueType> value) {
        if (!value.has_value()) {
            keep();
        } else {
            replace(*std::move(value));
        }
    }
    //! Append fresh elements.
    template <class... Args> void append(Args &&...args) {
        if (!result_) {
            result_ = Util::copy_prefix(source_, std::distance(source_.begin(), current_));
        }
        result_->emplace_back(std::forward<Args>(args)...);
    }
    //! Replace all remaining elements by the given ones.
    //!
    //! This drops the elements processed so far as well.
    void replace_all(Vector values) {
        result_ = std::move(values);
        current_ = source_.end();
    }
    //! Append fresh elements.
    template <class It> void extend(It begin, It end) {
        if (!result_) {
            result_ = Util::copy_prefix(source_, std::distance(source_.begin(), current_));
        }
        result_->insert(result_->end(), begin, end);
    }
    //! Get a const reference to the current vector.
    //!
    //! This returns a reference to the old vector if it does not have a new one.
    [[nodiscard]] auto value() const & -> Span {
        if (result_) {
            return *result_;
        }
        return source_;
    }
    //! Move out the new vector or return a copy of the old one.
    //!
    //! If there was a change, all source elements must have been handled.
    [[nodiscard]] auto value() && -> Vector {
        assert(!result_ || complete());
        if (result_) {
            return *std::move(result_);
        }
        return {source_.begin(), source_.end()};
    }
    //! Check if the old vector has been updated.
    [[nodiscard]] auto has_value() const -> bool { return result_.has_value(); }
    //! Move out the updated vector if there was a change.
    //!
    //! If there was a change, all source elements must have been handled.
    [[nodiscard]] auto as_optional() && -> std::optional<Vector> {
        assert(!result_ || complete());
        return std::move(result_);
    }
    //! Check if all elements have been processed.
    [[nodiscard]] auto complete() const { return current_ == source_.end(); }

  private:
    Span source_;
    std::optional<Vector> result_;
    Span::iterator current_;
};

//! Deduction guide to construct from a contiguous range.
template <std::ranges::contiguous_range R> ResultVec(R &&) -> ResultVec<std::ranges::range_value_t<R>>;

//! @}

} // namespace CppClingo::Util
