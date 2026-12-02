#pragma once

#include <clingo/util/algorithm.hh>
#include <clingo/util/immutable_value.hh>
#include <clingo/util/optional.hh>
#include <clingo/util/result.hh>

#include <cstddef>
#include <iterator>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace CppClingo::Input {

namespace Detail {

template <class R, class E, class B, class... Ps>
auto unpool_cross(R &res, [[maybe_unused]] E const &expr, B &build, Ps &&...pools) {
    res.emplace_back(build(std::forward<Ps>(pools)...));
}

template <auto tag, auto... tags, class R, class E, class B, class P, class... Es>
auto unpool_cross(R &res, E const &expr, B &build, P const &pool, Es const &...elems) {
    if (pool) {
        for (auto const &elem : *pool) {
            unpool_cross<tags...>(res, expr, build, elems..., elem);
        }
    } else {
        unpool_cross<tags...>(res, expr, build, elems..., expr.template get_value<tag>());
    }
}

} // namespace Detail

template <typename Span>
auto unpool_crossproduct(Span const &elems, auto unpool)
    -> std::optional<std::vector<std::vector<typename Span::value_type>>> {
    // setup values to unpool + offsets
    std::vector<std::tuple<size_t, size_t, size_t>> offsets;
    std::vector<typename Span::value_type> pool;
    bool has_value = false;
    size_t n = 0;
    for (auto const &elem : elems) {
        auto unpooled = unpool(elem);
        if (unpooled.has_value() && !has_value) {
            has_value = true;
            pool.reserve(elems.size());
            offsets.reserve(elems.size());
            for (auto it = elems.begin(), ie = it + n; it != ie; ++it) {
                offsets.emplace_back(pool.size(), pool.size(), pool.size() + 1);
                pool.emplace_back(*it);
            }
        }
        if (has_value) {
            offsets.emplace_back(pool.size(), pool.size(), pool.size());
            if (!unpooled.has_value()) {
                pool.emplace_back(elem);
            } else {
                std::move(unpooled->begin(), unpooled->end(), std::back_inserter(pool));
            }
            std::get<2>(offsets.back()) = pool.size();
        }
        ++n;
    }
    if (!has_value) {
        return std::nullopt;
    }
    // unpool if at least one element changed
    std::vector<std::vector<typename Span::value_type>> ret;
    for (bool cont = true; cont;) {
        std::vector<typename Span::value_type> res;
        for (auto const &[cur, begin, end] : offsets) {
            if (begin == end) {
                return ret;
            }
            res.emplace_back(pool[cur]);
        }
        ret.emplace_back(std::move(res));
        cont = false;
        for (auto &[cur, begin, end] : offsets) {
            ++cur;
            if (cur == end) {
                cur = begin;
            } else {
                cont = true;
                break;
            }
        }
    }
    return ret;
}

//! Unpool the given elements into one vector.
//!
//! Returns std::nullopt if no element was unpooled.
template <typename Span>
auto unpool_union(Span const &elems, auto unpool) -> std::optional<std::vector<typename Span::value_type>> {
    auto res = Util::ResultVec{elems};
    for (auto const &elem : elems) {
        if (auto unpooled = unpool(elem); unpooled.has_value()) {
            res.remove();
            for (auto &x : *unpooled) {
                res.append(std::move(x));
            }
        } else {
            res.keep();
        }
    }
    return std::move(res).as_optional();
}

//! Unpool the elements of a sequence in place.
//!
//! Unlike for a cross product, the result has a single alternative holding
//! the union of the unpooled elements.
template <typename Span>
auto unpool_in_place(Span const &elems, auto unpool)
    -> std::optional<std::vector<std::vector<typename Span::value_type>>> {
    return Util::transform(unpool_union(elems, unpool),
                           [](auto vec) { return Util::make_vec<decltype(vec)>(std::move(vec)); });
}

//! Unpool the elements of a pool.
//!
//! The result holds one element per pool element. A pool with a single
//! element that does not have to be unpooled is kept unless forced.
template <typename Span>
auto unpool_pool(Span const &pool, auto unpool, bool force = false)
    -> std::optional<std::vector<typename Span::value_type>> {
    auto res = unpool_union(pool, unpool);
    if (!res.has_value() && (force || pool.size() != 1)) {
        res.emplace(pool.begin(), pool.end());
    }
    return res;
}

//! Build the cross product of the unpooled attributes of the expression.
//!
//! Returns std::nullopt if no attribute was unpooled.
template <class E, class B, class U, class... A>
auto unpool_build(E const &expr, B build, U const &unpool, [[maybe_unused]] A... args) {
    using R = std::invoke_result_t<B, std::decay_t<decltype(expr.template get_value<A::tag>())>...>;
    // NOTE: braced initialization unpools the attributes from left to right
    auto pools = std::tuple{unpool(expr.template get_value<A::tag>())...};
    return std::apply(
        [&](auto const &...pool) -> std::optional<std::vector<R>> {
            if (!(pool.has_value() || ...)) {
                return std::nullopt;
            }
            std::vector<R> res;
            res.reserve((size_t{1} * ... * (pool.has_value() ? pool->size() : size_t{1})));
            Detail::unpool_cross<A::tag...>(res, expr, build, pool...);
            return res;
        },
        pools);
}

template <class T, class E, class U, class... A> auto unpool_rewrite(E const &expr, U const &unpool, A... args) {
    return unpool_build(
        expr,
        // NOLINTNEXTLINE
        [&]<class... V>(V &&...vals) -> T { return expr.update((args = std::forward<V>(vals))...); }, unpool,
        std::move(args)...);
}

} // namespace CppClingo::Input
