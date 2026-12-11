#include <clingo/ground/aggregate.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/print.hh>

#include <algorithm>

namespace CppClingo::Ground {

// definition of BoundAggr

void BoundAggr::accumulate(AggregateFunction fun, SymbolSpan tup, bool fact) {
    assert(fun != AggregateFunction::count && !tup.empty());
    if (fun == AggregateFunction::min) {
        auto &val = std::get<1>(bound_);
        val.first = std::min(tup.front(), val.first);
        if (fact) {
            val.second = std::min(tup.front(), val.second);
        }
    } else if (fun == AggregateFunction::max) {
        auto &val = std::get<1>(bound_);
        val.second = std::max(tup.front(), val.second);
        if (fact) {
            val.first = std::max(tup.front(), val.first);
        }
    } else {
        // NOTE: the element keys only store numeric weights, non-negative
        // ones for #sum+; zero weights do not change the bounds
        auto const &num = tup.front().num();
        auto &val = std::get<0>(bound_);
        if (fact) {
            val.first += num;
            val.second += num;
        } else if (num < 0) {
            val.first += num;
        } else {
            val.second += num;
        }
    }
}

auto BoundAggr::propagate(GuardVec const &guards, Symbol const *vals) const -> std::pair<bool, bool> {
    const auto *it = vals;
    bool fact = true;
    for (auto const &guard : guards) {
        auto rel = guard.first;
        auto res = std::visit(
            [it, rel]<class T>(T const &x) -> std::pair<bool, bool> {
                switch (rel) {
                    case Relation::less: {
                        return {x.first < *it, x.second < *it};
                    }
                    case Relation::less_equal: {
                        return {x.first <= *it, x.second <= *it};
                    }
                    case Relation::greater: {
                        return {x.second > *it, x.first > *it};
                    }
                    case Relation::greater_equal: {
                        return {x.second >= *it, x.first >= *it};
                    }
                    case Relation::equal: {
                        return {x.first <= *it && *it <= x.second, *it == x.first && *it == x.second};
                    }
                    case Relation::not_equal: {
                        return {*it != x.first || *it != x.second, x.first > *it || *it > x.second};
                    }
                }
                Util::unreachable();
            },
            bound_);
        if (!res.first) {
            return {false, false};
        }
        fact = fact && res.second;
        it = std::next(it);
    }
    return {true, fact};
}

auto BoundAggr::decide(AggregateFunction fun, GuardVec const &guards, Symbol const *vals) const -> std::optional<bool> {
    assert(fun != AggregateFunction::sum && fun != AggregateFunction::count);
    // the value lies in [L,sup] with L the lower bound of the facts or, for
    // #min, in [inf,U] with U their upper bound
    auto up = fun != AggregateFunction::min;
    const auto *it = vals;
    auto fact = true;
    for (auto const &guard : guards) {
        auto rel = guard.first;
        // check whether the guard can still hold (first) and whether it
        // holds no matter which tuples follow (second)
        auto res = std::visit(
            [it, rel, up]<class T>(T const &x) -> std::pair<bool, bool> {
                if (up) {
                    auto const &l = x.first;
                    switch (rel) {
                        case Relation::less: {
                            return {l < *it, false};
                        }
                        case Relation::less_equal:
                        case Relation::equal: {
                            return {l <= *it, false};
                        }
                        case Relation::greater:
                        case Relation::not_equal: {
                            return {true, l > *it};
                        }
                        case Relation::greater_equal: {
                            return {true, l >= *it};
                        }
                    }
                } else {
                    auto const &u = x.second;
                    switch (rel) {
                        case Relation::less:
                        case Relation::not_equal: {
                            return {true, u < *it};
                        }
                        case Relation::less_equal: {
                            return {true, u <= *it};
                        }
                        case Relation::greater: {
                            return {u > *it, false};
                        }
                        case Relation::greater_equal:
                        case Relation::equal: {
                            return {u >= *it, false};
                        }
                    }
                }
                Util::unreachable();
            },
            bound_);
        if (!res.first) {
            return false;
        }
        fact = fact && res.second;
        it = std::next(it);
    }
    return fact ? std::make_optional(true) : std::nullopt;
}

auto BoundAggr::init_(AggregateFunction fun) -> Bound {
    if (fun == AggregateFunction::min) {
        return Bound{std::in_place_index<1>, SymbolStore::sup(), SymbolStore::sup()};
    }
    if (fun == AggregateFunction::max) {
        return Bound{std::in_place_index<1>, SymbolStore::inf(), SymbolStore::inf()};
    }
    return Bound{std::in_place_index<0>, 0, 0};
}

// definition of AtomAggrElems

void AtomAggrElems::add_elem(size_t idx) {
    elems_.emplace_back(idx);
}

auto AtomAggrElems::elems() const -> std::span<size_t const> {
    return elems_;
}

auto AtomAggrElems::todo() const -> std::span<size_t const> {
    return std::span{elems_}.subspan(static_cast<size_t>(propagated_));
}

auto AtomAggrElems::uid() const -> std::optional<size_t> {
    return uid_ != invalid_offset ? std::make_optional(uid_) : std::nullopt;
}

void AtomAggrElems::uid(size_t uid) {
    assert(uid_ == invalid_offset || uid_ == uid);
    uid_ = uid;
}

auto AtomAggrElems::enqueue_(bool pending) -> bool {
    if (enqueued_ == 0 && pending) {
        enqueued_ = 1;
        return true;
    }
    return false;
}

void AtomAggrElems::dequeue_() {
    assert(enqueued_ != 0);
    propagated_ = elems_.size();
    enqueued_ = 0;
}

// definition of AtomKeyAggr and ElementKeyAggr

// NOLINTBEGIN

AtomKeyAggr::AtomKeyAggr([[maybe_unused]] priv_tag tag, EvalContext const &ctx, VariableVec const &global,
                         GuardVec const &guards, bool &res) {
    auto *it = syms_;
    for (auto const &var : global) {
        *it++ = ctx.ass()[var].value();
    }
    for (auto const &guard : guards) {
        if (auto val = guard.second->eval(ctx); val) {
            *it++ = *val;
        } else {
            return;
        }
    }
    res = true;
}

AtomKeyAggr::AtomKeyAggr([[maybe_unused]] priv_tag tag, Symbol const *tuple, size_t n) {
    std::copy_n(tuple, n, syms_);
}

auto AtomKeyAggr::construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx, VariableVec const &global,
                            GuardVec const &guards, AtomKeyAggr *&target) -> bool {
    if (target == nullptr) {
        auto n = (global.size() + guards.size()) * sizeof(Symbol);
        target = static_cast<AtomKeyAggr *>(mbr.allocate(n, alignof(AtomKeyAggr)));
    } else {
        std::destroy_at(target);
    }
    bool res = false;
    std::construct_at(target, priv_tag{}, ctx, global, guards, res);
    return res;
}

void AtomKeyAggr::construct(std::pmr::monotonic_buffer_resource &mbr, Symbol const *tuple, size_t n,
                            AtomKeyAggr *&target) {
    if (target == nullptr) {
        target = static_cast<AtomKeyAggr *>(mbr.allocate(n * sizeof(Symbol), alignof(AtomKeyAggr)));
    } else {
        std::destroy_at(target);
    }
    std::construct_at(target, priv_tag{}, tuple, n);
}

auto AtomKeyAggr::syms() const -> Symbol const * {
    return syms_;
}

ElementKeyAggr::ElementKeyAggr([[maybe_unused]] priv_tag tag, EvalContext const &ctx, AggregateFunction fun,
                               size_t atom_idx, UTermVec const &tuple, bool &logged, bool &res)
    : n_{tuple.size()}, atom_idx_{atom_idx} {
    // NOTE: the rewrite drops elements with empty tuples and count
    // aggregates have a weight
    assert(fun != AggregateFunction::count && !tuple.empty());
    auto *it = syms_;
    auto jt = tuple.begin();
    if (auto val = eval_weight(ctx, fun, **jt, logged, false); val) {
        *it = *val;
    } else {
        return;
    }
    // evaluate the remaining terms
    for (++jt, ++it; jt != tuple.end(); ++jt, ++it) {
        if (auto val = (*jt)->eval(ctx); val) {
            *it = *val;
        } else {
            return;
        }
    }
    res = true;
}

auto ElementKeyAggr::construct(std::pmr::monotonic_buffer_resource &mbr, EvalContext const &ctx, AggregateFunction fun,
                               size_t atom_idx, UTermVec const &tuple, bool &logged, ElementKeyAggr *&target) -> bool {
    auto n = sizeof(ElementKeyAggr) + tuple.size() * sizeof(Symbol);
    if (target == nullptr) {
        target = static_cast<ElementKeyAggr *>(mbr.allocate(n, alignof(ElementKeyAggr)));
    } else {
        std::destroy_at(target);
    }
    bool res = false;
    std::construct_at(target, priv_tag{}, ctx, fun, atom_idx, tuple, logged, res);
    return res;
}

auto ElementKeyAggr::span() const -> SymbolSpan {
    return SymbolSpan{syms_, n_};
}

auto ElementKeyAggr::hash() const -> size_t {
    return Util::value_hash_combine(n_, atom_idx_, span());
}

auto operator==(ElementKeyAggr const &a, ElementKeyAggr const &b) -> bool {
    return a.atom_idx_ == b.atom_idx_ && a.n_ == b.n_ && std::equal(a.span().begin(), a.span().end(), b.span().begin());
}

// NOLINTEND

void print_aggr(std::ostream &out, AggregateFunction fun, VariableVec const &global, GuardVec const &guards,
                size_t index) {
    auto it = guards.begin();
    if (guards.size() > 1) {
        out << *it->second << " " << flip(it->first) << " ";
        ++it;
    }
    out << fun << "(" << Util::p_range(global, [](std::ostream &out, auto var) { out << "X_" << var; }) << ")";
    if (index != stratified_index) {
        out << "[" << index << "]";
    }
    for (auto ie = guards.end(); it != ie; ++it) {
        out << " " << it->first << " " << *it->second;
    }
}

void add_cond(Util::small_vector<size_t> &conds, size_t cond) {
    if (conds.empty() || conds.back() < cond) {
        conds.emplace_back(cond);
    } else if (auto *it = std::ranges::lower_bound(conds, cond); *it != cond) {
        conds.emplace(it, cond);
    }
}

void print_elem_head(std::ostream &out, VariableVec const &global, UTermVec const &tuple,
                     std::optional<Term const *> head) {
    auto p_var = [](std::ostream &out, auto const &x) { out << "X_" << x; };
    auto p_term = [](std::ostream &out, auto const &x) { out << *x; };
    out << "#elem(g(" << Util::p_range(global, p_var) << "),";
    if (head) {
        if (*head != nullptr) {
            out << **head;
        } else {
            out << "#true";
        }
        out << ",";
    }
    out << "t(" << Util::p_range(tuple, p_term) << "))";
}

void guard_values(GuardVec const &guards, Symbol const *vals, std::vector<OutputStm::Guard> &out) {
    out.clear();
    for (auto const &guard : guards) {
        out.emplace_back(guard.first, *vals);
        vals = std::next(vals);
    }
}

} // namespace CppClingo::Ground
