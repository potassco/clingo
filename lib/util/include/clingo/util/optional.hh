#pragma once

#include <functional>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace CppClingo::Util {

//! @addtogroup util_optional
//! @{

//! Check if the given type is a std::optional.
template <class T> inline constexpr bool is_optional = false;

//! Check if the given type is a std::optional.
template <class T> inline constexpr bool is_optional<std::optional<T>> = true;

//! Implementation of std::optional<T>::transform.
//!
//! The optional can be passed with any value category, which is forwarded to
//! the function.
template <class O, class F>
    requires is_optional<std::remove_cvref_t<O>>
constexpr auto transform(O &&opt, F &&fun) {
    using R = std::remove_cv_t<std::invoke_result_t<F, decltype(*std::forward<O>(opt))>>;
    if (opt.has_value()) {
        return std::optional<R>(std::invoke(std::forward<F>(fun), *std::forward<O>(opt)));
    }
    return std::optional<R>{};
}

//! Implementation of std::optional<T>::and_then.
//!
//! The optional can be passed with any value category, which is forwarded to
//! the function.
template <class O, class F>
    requires is_optional<std::remove_cvref_t<O>>
constexpr auto and_then(O &&opt, F &&fun) {
    using R = std::remove_cvref_t<std::invoke_result_t<F, decltype(*std::forward<O>(opt))>>;
    if (opt.has_value()) {
        return R(std::invoke(std::forward<F>(fun), *std::forward<O>(opt)));
    }
    return R{};
}

//! Map the given function over the elements of an optional vector.
//!
//! The elements are moved into the function.
template <class T, class F>
auto transform_vec(std::optional<std::vector<T>> vec, F const &fun)
    -> std::optional<std::vector<std::remove_cv_t<std::invoke_result_t<F const &, T>>>> {
    if (!vec.has_value()) {
        return std::nullopt;
    }
    auto res = std::vector<std::remove_cv_t<std::invoke_result_t<F const &, T>>>{};
    res.reserve(vec->size());
    for (auto &elem : *vec) {
        res.emplace_back(std::invoke(fun, std::move(elem)));
    }
    return res;
}

//! @}

} // namespace CppClingo::Util
