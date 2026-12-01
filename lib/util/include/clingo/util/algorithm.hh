#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace CppClingo::Util {

//! @addtogroup util_algorithm
//! @{

//! Return a vector with the first n elements of the given range.
//!
//! The vector reserves space for all elements of the range because it is
//! typically extended afterwards (see ResultVec).
template <class Rng>
auto copy_prefix(Rng const &rng, size_t n) -> std::vector<std::remove_const_t<typename Rng::value_type>> {
    std::vector<std::remove_const_t<typename Rng::value_type>> ret;
    ret.reserve(rng.size());
    for (auto it = rng.begin(), ie = it + n; it != ie; ++it) {
        ret.emplace_back(*it);
    }
    return ret;
}

//! Create a vector from the given elements.
//!
//! Unlike with an initializer list, the elements are moved into the vector.
template <class T, class... Ts> auto make_vec(Ts &&...args) -> std::vector<T> {
    std::vector<T> res;
    res.reserve(sizeof...(Ts));
    (res.emplace_back(std::forward<Ts>(args)), ...);
    return res;
}

//! Map a range into the given container using a function.
//!
//! The container is cleared first, which allows for reusing its storage.
template <class Container, std::ranges::input_range Rng, class Fun>
void into_vec(Container &vec, Rng &&rng, Fun &&fun) { // NOLINT(cppcoreguidelines-missing-std-forward)
    vec.clear();
    if constexpr (std::ranges::forward_range<Rng> && requires { vec.reserve(size_t{}); }) {
        vec.reserve(std::ranges::distance(rng));
    }
    std::ranges::transform(rng, std::back_inserter(vec), std::forward<Fun>(fun));
}

//! Map a range into a new container using a function.
//!
//! The container defaults to a vector of the results of the function.
template <class Container = void, std::ranges::input_range Rng, class Fun>
auto to_vec(Rng &&rng, Fun &&fun) { // NOLINT(cppcoreguidelines-missing-std-forward)
    using Result = std::conditional_t<
        std::is_void_v<Container>,
        std::vector<std::remove_cvref_t<std::invoke_result_t<Fun &, std::ranges::range_reference_t<Rng>>>>, Container>;
    auto res = Result{};
    if constexpr (std::ranges::forward_range<Rng> && requires { res.reserve(size_t{}); }) {
        res.reserve(std::ranges::distance(rng));
    }
    std::ranges::transform(rng, std::back_inserter(res), std::forward<Fun>(fun));
    return res;
}

//! Remove all elements from the container matching the given predicate.
//!
//! Returns the number of removed elements. For standard containers, this is
//! the same as std::erase_if but it also works for the containers of the tsl
//! library.
template <class Vec, class Pred> auto erase_if(Vec &vec, Pred pred) -> size_t {
    auto it = std::ranges::remove_if(vec, std::move(pred));
    auto n = vec.end() - it;
    vec.erase(it, vec.end());
    return n;
}

//! @}

} // namespace CppClingo::Util
