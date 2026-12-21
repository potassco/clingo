#include <algorithm>
#include <clingo/core/symbol.hh>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// NOLINTBEGIN(readability-magic-numbers)

namespace CppClingo {

// Note: to enable ADL for catch
using SL = std::initializer_list<Symbol>;
auto operator==(SymbolSpan a, SL b) -> bool {
    return std::ranges::equal(a, b);
}

constexpr auto operator""_uz(unsigned long long n) -> std::size_t {
    return n;
}

namespace Test {

namespace {

template <class F> void with_store(F fun) {
    fun(*make_symbol_store(false, false));
    fun(*make_symbol_store(true, false));
    fun(*make_symbol_store(false, true));
    fun(*make_symbol_store(true, true));
}

//! An owner marking a vector of symbols.
class VecOwner : public SymbolOwner {
  public:
    explicit VecOwner(SymbolStore &store) : store_{&store} { store_->gc_add_owner(*this); }
    VecOwner(VecOwner const &) = delete;
    ~VecOwner() override { store_->gc_del_owner(*this); }
    void mark(SymbolCollector &gc) const override {
        for (auto const &sym : syms_) {
            gc.mark(sym);
        }
    }
    auto syms() -> SymbolVec & { return syms_; }

  private:
    SymbolVec syms_;
    SymbolStore *store_;
};

auto to_str(Symbol sym) -> std::string {
    std::ostringstream oss;
    oss << sym;
    return oss.str();
}

} // namespace

TEST_CASE("symbol_number") {
    auto store = make_symbol_store(false, false);
    auto const *s4 = "36418466314618764817364812364687641684123646418";
    auto n1 = store->num_ref(Number(1));
    auto n2 = store->num_ref(Number(2));
    auto n3 = store->num_ref(Number(-1));
    auto n4 = store->num_ref(Number(s4));

    REQUIRE(n1.type() == SymbolType::number);
    REQUIRE(n2.type() == SymbolType::number);
    REQUIRE(n3.type() == SymbolType::number);
    REQUIRE(n4.type() == SymbolType::number);

    REQUIRE(to_str(n1) == "1");
    REQUIRE(to_str(n2) == "2");
    REQUIRE(to_str(n3) == "-1");
    REQUIRE(to_str(n4) == s4);

    REQUIRE(n1.num() == 1);
    REQUIRE(n2.num() == 2);
    REQUIRE(n3.num() == -1);

    REQUIRE(n1 == n1);
    REQUIRE(!(n1 == n2));

    REQUIRE(!n1.has_sign());
    REQUIRE(n3.has_sign());
    REQUIRE(!n4.has_sign());

    REQUIRE(store->gc(false) == std::make_tuple(0_uz, 0_uz, 1_uz));
}

TEST_CASE("symbol_tuple_find") {
    with_store([](SymbolStore &store) {
        auto one = SymbolStore::num_ref(1);
        auto two = SymbolStore::num_ref(2);
        // the empty tuple always exists
        REQUIRE(store.tup_find(SL{}) == store.tup_ref(SL{}));
        REQUIRE(store.tup_find(SL{one, two}) == std::nullopt);
        auto shared = std::vector<SharedSymbol>{SymbolStore::num(1), SymbolStore::num(2)};
        auto tup = store.tup(shared);
        REQUIRE(to_str(*tup) == "(1,2)");
        REQUIRE(store.tup_find(SL{one, two}) == *tup);
        REQUIRE(store.tup_find(SL{two, one}) == std::nullopt);
    });
}

TEST_CASE("symbol_constant") {
    auto n1 = SymbolStore::inf();
    auto n2 = SymbolStore::sup();

    REQUIRE(to_str(n1) == "#inf");
    REQUIRE(to_str(n2) == "#sup");

    REQUIRE(n1.type() == SymbolType::inf);
    REQUIRE(n2.type() == SymbolType::sup);
    REQUIRE(n1 == n1);
    REQUIRE(!(n1 == n2));
}

TEST_CASE("string") {
    with_store([](SymbolStore &store) {
        auto sx1 = store.string_ref("x");
        auto sx2 = store.string_ref("x");
        auto sy = store.string_ref("y");

        REQUIRE(sx1 == sx1);
        REQUIRE(sx1 == sx2);
        REQUIRE(!(sx1 == sy));
        REQUIRE(sx1 < sy);
        REQUIRE(!(sy < sx1));
        REQUIRE(sy > sx1);
        REQUIRE(!(sx1 > sy));

        REQUIRE(store.gc(false) == std::make_tuple(0_uz, 0_uz, 2_uz));
    });
}

TEST_CASE("symbol_string") {
    with_store([](SymbolStore &store) {
        auto sx = store.string_ref("x");
        auto sy = store.string_ref("y");
        auto sym_sx = SymbolStore::str_ref(sx);
        auto sym_sy = SymbolStore::str_ref(sy);

        REQUIRE(to_str(sym_sx) == "\"x\"");
        REQUIRE(to_str(sym_sy) == "\"y\"");

        REQUIRE(sym_sx.type() == SymbolType::string);
        REQUIRE(sym_sx.str() == sx);
        REQUIRE(!(sym_sx.str() == sy));
        REQUIRE(sym_sx == sym_sx);
        REQUIRE(!(sym_sx == sym_sy));
        REQUIRE(sym_sx < sym_sy);
        REQUIRE(sym_sy > sym_sx);
        REQUIRE(!(sym_sy < sym_sx));
        REQUIRE(!(sym_sx > sym_sy));

        REQUIRE(store.gc(false) == std::make_tuple(0_uz, 0_uz, 2_uz));
    });
}

TEST_CASE("symbol_compare") {
    with_store([](SymbolStore &store) {
        // strings are compared by length-aware views
        auto a = store.string_ref(std::string_view{"\0a", 2});
        auto b = store.string_ref(std::string_view{"\0b", 2});
        REQUIRE(!a.empty());
        REQUIRE(a.size() == 2);
        REQUIRE(SymbolStore::str_ref(a) < SymbolStore::str_ref(b));
        REQUIRE(SymbolStore::str_ref(store.string_ref("ab")) < SymbolStore::str_ref(store.string_ref("abc")));
        // numbers
        REQUIRE(store.num_ref(Number{-3}) < store.num_ref(Number{2}));
        REQUIRE(store.num_ref(Number{2}) < store.num_ref(Number{"3000000000"}));
        REQUIRE(store.num_ref(Number{"-3000000000"}) < store.num_ref(Number{-2}));
        // the order follows clingo 5:
        //   #inf < numbers < constants < strings < tuples and functions < #sup
        auto x = store.string_ref("x");
        auto f = store.string_ref("f");
        auto g = store.string_ref("g");
        auto one = store.num_ref(Number{1});
        auto two = store.num_ref(Number{2});
        auto order = std::vector<Symbol>{
            SymbolStore::inf(),
            store.num_ref(Number{1}),
            store.tup_ref(SL{}),                   // ()
            store.fun_ref(f, SL{}, false),         // f
            store.fun_ref(g, SL{}, false),         // g
            store.fun_ref(f, SL{}, true),          // -f
            SymbolStore::str_ref(x),               // "x"
            store.tup_ref(SL{two}),                // (2,)
            store.fun_ref(f, SL{one}, false),      // f(1)
            store.fun_ref(g, SL{one}, false),      // g(1)
            store.tup_ref(SL{one, one}),           // (1,1)
            store.fun_ref(f, SL{one, one}, false), // f(1,1)
            store.fun_ref(f, SL{one}, true),       // -f(1)
            store.fun_ref(f, SL{one, one}, true),  // -f(1,1)
            SymbolStore::sup(),
        };
        for (size_t i = 0; i < order.size(); ++i) {
            for (size_t j = 0; j < order.size(); ++j) {
                CAPTURE(to_str(order[i]), to_str(order[j]));
                REQUIRE((compare(order[i], order[j]) <=> 0) == (i <=> j));
            }
        }
        // big numbers are compared to symbols by value
        auto big = Number{"3000000000"};
        auto sym = store.num_ref(Number{"3000000000"});
        REQUIRE(big == sym);
        REQUIRE(sym == big);
        REQUIRE(!(Number{"3000000001"} == sym));
    });
}

TEST_CASE("symbol_tuple") {
    with_store([](SymbolStore &store) {
        auto n0 = store.num_ref(Number(0));
        auto n1 = store.num_ref(Number(1));
        auto n2 = store.num_ref(Number(2));
        auto n3 = store.num_ref(Number(3));

        auto t1 = store.tup_ref(SL{});
        auto t2 = store.tup_ref(SL{n0});
        auto t3 = store.tup_ref(SL{n0, n1});
        auto t4 = store.tup_ref(SL{n0, n1, n2});
        auto t5 = store.tup_ref(SL{n0, n1, n3});
        auto t6 = store.tup_ref(SL{n0, n1, n3});

        REQUIRE(t1.type() == SymbolType::tuple);
        REQUIRE(t2.type() == SymbolType::tuple);
        REQUIRE(t3.type() == SymbolType::tuple);
        REQUIRE(t4.type() == SymbolType::tuple);
        REQUIRE(t5.type() == SymbolType::tuple);
        REQUIRE(t6.type() == SymbolType::tuple);

        REQUIRE(to_str(t1) == "()");
        REQUIRE(to_str(t2) == "(0,)");
        REQUIRE(to_str(t3) == "(0,1)");
        REQUIRE(to_str(t4) == "(0,1,2)");
        REQUIRE(to_str(t5) == "(0,1,3)");
        REQUIRE(to_str(t6) == "(0,1,3)");

        REQUIRE(t1.args().empty());
        REQUIRE(t2.args() == SL{n0});
        REQUIRE(t3.args() == SL{n0, n1});
        REQUIRE(t4.args() == SL{n0, n1, n2});
        REQUIRE(t5.args() == SL{n0, n1, n3});
        REQUIRE(t6.args() == SL{n0, n1, n3});

        REQUIRE(t4 != t5);
        REQUIRE(t4 != t6);
        REQUIRE(t5 == t6);

        size_t n = 1 << 20;
        std::vector<Symbol> args;
        args.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            args.emplace_back(store.num_ref(Number(static_cast<int32_t>(i))));
        }
        auto t = store.tup_ref(SymbolSpan{args.data(), args.size()});
        REQUIRE(t.type() == SymbolType::tuple);
        REQUIRE(t.args().size() == n);

        REQUIRE(store.gc(false) == std::make_tuple(0_uz, 0_uz, 5_uz));
    });
}

TEST_CASE("symbol_function") {
    with_store([](SymbolStore &store) {
        auto s1 = store.string_ref("f");
        auto s2 = store.string_ref("g");

        auto n0 = store.num_ref(Number(0));
        auto n1 = store.num_ref(Number(1));
        auto n2 = store.num_ref(Number(2));
        auto n3 = store.num_ref(Number(3));

        auto f1 = store.fun_ref(s1, SL{}, false);
        auto g1 = store.fun_ref(s1, SL{}, true);
        auto f2 = store.fun_ref(s1, SL{n0}, false);
        auto f3 = store.fun_ref(s1, SL{n0, n1}, false);
        auto f4 = store.fun_ref(s1, SL{n0, n1, n2}, false);
        auto f5 = store.fun_ref(s1, SL{n0, n1, n3}, false);
        auto f6 = store.fun_ref(s1, SL{n0, n1, n3}, false);
        auto f7 = store.fun_ref(s2, SL{n0, n1, n3}, false);
        auto g7 = store.fun_ref(s2, SL{n0, n1, n3}, true);

        REQUIRE(f1.type() == SymbolType::function);
        REQUIRE(g1.type() == SymbolType::function);
        REQUIRE(f2.type() == SymbolType::function);
        REQUIRE(f3.type() == SymbolType::function);
        REQUIRE(f4.type() == SymbolType::function);
        REQUIRE(f5.type() == SymbolType::function);
        REQUIRE(f6.type() == SymbolType::function);
        REQUIRE(f7.type() == SymbolType::function);
        REQUIRE(g7.type() == SymbolType::function);

        REQUIRE(to_str(f1) == "f");
        REQUIRE(to_str(g1) == "-f");
        REQUIRE(to_str(f2) == "f(0)");
        REQUIRE(to_str(f3) == "f(0,1)");
        REQUIRE(to_str(f4) == "f(0,1,2)");
        REQUIRE(to_str(f5) == "f(0,1,3)");
        REQUIRE(to_str(f6) == "f(0,1,3)");
        REQUIRE(to_str(f7) == "g(0,1,3)");
        REQUIRE(to_str(g7) == "-g(0,1,3)");

        REQUIRE(!f1.has_sign());
        REQUIRE(g1.has_sign());
        REQUIRE(f1 != g1);
        REQUIRE(!f7.has_sign());
        REQUIRE(g7.has_sign());
        REQUIRE(f7 != g7);

        REQUIRE(f1.name() == s1);
        REQUIRE(f2.name() == s1);
        REQUIRE(f3.name() == s1);
        REQUIRE(f4.name() == s1);
        REQUIRE(f5.name() == s1);
        REQUIRE(f6.name() == s1);
        REQUIRE(f7.name() == s2);
        REQUIRE(f6.name() != f7.name());

        REQUIRE(f1.args().empty());
        REQUIRE(f2.args() == SL{n0});
        REQUIRE(f3.args() == SL{n0, n1});
        REQUIRE(f4.args() == SL{n0, n1, n2});
        REQUIRE(f5.args() == SL{n0, n1, n3});
        REQUIRE(f6.args() == SL{n0, n1, n3});
        REQUIRE(f7.args() == SL{n0, n1, n3});

        REQUIRE(f4 != f5);
        REQUIRE(f4 != f6);
        REQUIRE(f5 == f6);
        REQUIRE(f6 != f7);

        size_t n = 1 << 20;
        std::vector<Symbol> args;
        args.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            args.emplace_back(store.num_ref(Number(static_cast<int32_t>(i))));
        }
        auto t = store.fun_ref(s1, SymbolSpan{args.data(), args.size()}, false);
        REQUIRE(t.type() == SymbolType::function);
        REQUIRE(t.name() == s1);
        REQUIRE(t.args().size() == n);

        REQUIRE(store.gc(false) == std::make_tuple(0_uz, 0_uz, 8_uz));
    });
}

TEST_CASE("symbol_shared") {
    with_store([](SymbolStore &store) {
        auto s1 = store.string("f");
        auto s2 = store.string_ref("g");
        auto s3 = store.string_ref("h"); // collected

        auto n0 = store.num(Number("23456789024378972095798457"));
        auto n1 = store.num_ref(Number("23456789024378972095798458"));
        auto n2 = store.num_ref(Number("23456789024378972095798459")); // collected

        auto f1 = store.fun(*s1, SL{*n0}, false);
        auto f2 = store.fun(s2, SL{n1}, false);
        [[maybe_unused]] auto f3 = store.fun_ref(s3, SL{n2}, false); // collected

        REQUIRE(store.gc(false) == std::make_tuple(0_uz, 6_uz, 3_uz));
    });
}

TEST_CASE("symbol_owner") {
    with_store([](SymbolStore &store) {
        {
            auto owner = VecOwner{store};
            owner.syms().emplace_back(
                store.fun_ref(store.string_ref("f"), SL{CppClingo::SymbolStore::num_ref(1)}, false));
            // NOTE: a function without arguments is stored as its name
            [[maybe_unused]] auto g = store.fun_ref(store.string_ref("g"), {}, false); // collected
            auto res = store.gc(false);
            REQUIRE(res.has_value());
            CAPTURE(std::get<0>(*res), std::get<1>(*res), std::get<2>(*res));
            REQUIRE(res == std::make_tuple(1_uz, 2_uz, 1_uz));
            REQUIRE(to_str(owner.syms().front()) == "f(1)");
        }
        REQUIRE(store.gc(false) == std::make_tuple(0_uz, 0_uz, 2_uz));
    });
}

//! Probe whether a requested collection has been served.
//!
//! The probe keeps the name g but not the function g(1), which can be looked
//! up without touching collected symbols. It must be created while the store
//! is blocked.
class Probe {
  public:
    explicit Probe(SymbolStore &store) : store_{&store}, owner_{store} {
        name_ = store.string_ref("g");
        owner_.syms().emplace_back(store.fun_ref(name_, {}, false));
        std::ignore = store.fun_ref(name_, SL{SymbolStore::num_ref(1)}, false);
    }
    //! Check whether g(1) has not been collected yet.
    [[nodiscard]] auto alive() const -> bool {
        return store_->fun_find(name_, SL{SymbolStore::num_ref(1)}, false).has_value();
    }

  private:
    SymbolStore *store_;
    VecOwner owner_;
    String name_;
};

TEST_CASE("symbol_gc_yield") {
    SECTION("no request") {
        with_store([](SymbolStore &store) {
            auto owner = VecOwner{store};
            {
                auto lock = GCLock{store};
                owner.syms().emplace_back(store.fun_ref(store.string_ref("f"), {}, false));
                [[maybe_unused]] auto g = store.fun_ref(store.string_ref("g"), {}, false);
                store.gc_yield();
#ifndef CLINGO_GC_STRESS
                // NOTE: the floating symbol is collected in stress mode
                REQUIRE(to_str(g) == "g");
#endif
            }
            REQUIRE(to_str(owner.syms().front()) == "f");
        });
    }
    SECTION("request at yield") {
        with_store([](SymbolStore &store) {
            auto lock = GCLock{store};
            auto probe = Probe{store};
            REQUIRE(!store.gc(false).has_value());
            REQUIRE(probe.alive());
            store.gc_yield();
            REQUIRE(!probe.alive());
        });
    }
    SECTION("request at last unblock") {
        with_store([](SymbolStore &store) {
            auto outer = std::optional<GCLock>{store};
            auto probe = std::optional<Probe>{};
            {
                auto inner = GCLock{store};
                probe.emplace(store);
                // NOTE: deferred collections never bulk delete symbols,
                // which would delete the name held by the probe
                REQUIRE(!store.gc(true).has_value());
                // NOTE: requests are not served at nested blocks
                store.gc_yield();
                REQUIRE(probe->alive());
            }
            REQUIRE(probe->alive());
            outer.reset();
            REQUIRE(!probe->alive());
        });
    }
    SECTION("nested request at yield") {
        with_store([](SymbolStore &store) {
            auto outer = GCLock{store};
            auto probe = std::optional<Probe>{};
            {
                auto inner = GCLock{store};
                probe.emplace(store);
                REQUIRE(!store.gc(false).has_value());
            }
            store.gc_yield();
            REQUIRE(!probe->alive());
        });
    }
    SECTION("try without request") {
        with_store([](SymbolStore &store) {
            auto outer = std::optional<GCLock>{store};
            auto probe = std::optional<Probe>{};
            {
                auto inner = GCLock{store};
                probe.emplace(store);
                REQUIRE(!store.gc_try(false).has_value());
            }
            outer.reset();
            REQUIRE(probe->alive());
            REQUIRE(store.gc_try(false).has_value());
            REQUIRE(!probe->alive());
        });
    }
    SECTION("other stores") {
        // NOTE: blocks on other stores do not keep a thread from serving a
        // request
        auto other = make_symbol_store(true, true);
        auto store = make_symbol_store(true, true);
        auto other_lock = GCLock{*other};
        auto lock = GCLock{*store};
        auto probe = Probe{*store};
        REQUIRE(!store->gc(false).has_value());
        store->gc_yield();
        REQUIRE(!probe.alive());
    }
#ifndef __EMSCRIPTEN__
    SECTION("other blocker") {
        // NOTE: a yield does not serve a request while another thread blocks
        // and the other thread's unblock does not serve it while this thread
        // blocks; neither waits for the other
        auto store = make_symbol_store(true, true);
        auto blocking = std::atomic_bool{false};
        auto release = std::atomic_bool{false};
        auto thread = std::thread{[&] {
            auto lock = GCLock{*store};
            blocking = true;
            while (!release) {
                std::this_thread::yield();
            }
        }};
        while (!blocking) {
            std::this_thread::yield();
        }
        auto lock = GCLock{*store};
        auto probe = Probe{*store};
        CHECK(!store->gc(false).has_value());
        store->gc_yield();
        CHECK(probe.alive());
        release = true;
        thread.join();
        REQUIRE(probe.alive());
        store->gc_yield();
        REQUIRE(!probe.alive());
    }
    SECTION("foreign lock") {
        // NOTE: models a thread holding a block while waiting for a lock like
        // Python's global interpreter lock, which is held by a thread
        // requesting a collection and taking blocks
        auto store = make_symbol_store(true, true);
        auto gil = std::mutex{};
        auto blocking = std::atomic_bool{false};
        auto main = std::unique_lock{gil};
        auto thread = std::thread{[&] {
            auto lock = GCLock{*store};
            blocking = true;
            auto wait = std::unique_lock{gil};
            store->gc_yield();
        }};
        while (!blocking) {
            std::this_thread::yield();
        }
        CHECK(!store->gc(false).has_value());
        {
            auto lock = GCLock{*store};
            CHECK(to_str(store->fun_ref(store->string_ref("h"), {}, false)) == "h");
        }
        main.unlock();
        thread.join();
        // NOTE: the floating string has been collected at the yield
        REQUIRE(store->gc(false) == std::make_tuple(0_uz, 0_uz, 0_uz));
    }
#endif
    SECTION("throwing owner") {
        // NOTE: a failed collection leaves no marks behind, which would keep
        // symbols released afterward alive in the next collection; the owner
        // marks its symbols before failing
        struct ThrowOwner : SymbolOwner {
            void mark(SymbolCollector &gc) const override {
                for (auto const &sym : syms) {
                    gc.mark(sym);
                }
                if (fail) {
                    throw std::runtime_error{"mark"};
                }
            }
            SymbolVec syms;
            bool fail = true;
        };
        with_store([](SymbolStore &store) {
            auto owner = ThrowOwner{};
            store.gc_add_owner(owner);
            {
                auto f = store.fun(store.string_ref("f"), SL{SymbolStore::num_ref(1)}, false);
                auto g = store.fun_ref(store.string_ref("g"), SL{SymbolStore::num_ref(1)}, false);
                owner.syms.emplace_back(store.fun_ref(store.string_ref("h"), SL{g}, false));
                REQUIRE_THROWS(store.gc(false));
                {
                    // NOTE: requests served at the last unblock drop errors
                    auto lock = GCLock{store};
                    REQUIRE(!store.gc(false).has_value());
                }
                REQUIRE(to_str(*f) == "f(1)");
                REQUIRE(to_str(owner.syms.front()) == "h(g(1))");
                owner.syms.clear();
            }
            owner.fail = false;
            REQUIRE(store.gc(false) == std::make_tuple(1_uz, 0_uz, 6_uz));
            store.gc_del_owner(owner);
        });
    }
#ifndef CLINGO_GC_STRESS
    // NOTE: stress builds collect at every yield
    SECTION("automatic collection") {
        // NOTE: the threshold is the minimum because the store is empty when
        // configured; reaching it requests a collection, which the next yield
        // serves
        with_store([](SymbolStore &store) {
            auto lock = GCLock{store};
            store.gc_configure(1, 4);
            auto shared_name = store.string("f");
            auto name = *shared_name;
            auto probe = [&] { return store.fun_find(name, SL{SymbolStore::num_ref(0)}, false).has_value(); };
            // NOTE: the name and f(0) count as created
            std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(0)}, false);
            std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(1)}, false);
            store.gc_yield();
            REQUIRE(probe());
            std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(2)}, false);
            store.gc_yield();
            REQUIRE(!probe());
            // NOTE: only the name survived, so the minimum applies again
            std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(0)}, false);
            store.gc_yield();
            REQUIRE(probe());
            store.gc_configure(0, 0);
            for (auto i = 1; i < 10; ++i) {
                std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(i)}, false);
            }
            store.gc_yield();
            REQUIRE(probe());
            REQUIRE_THROWS_AS(store.gc_configure(-1, 0), std::invalid_argument);
        });
    }
    SECTION("failed automatic collection") {
        // NOTE: a failed collection rearms the threshold so that creating
        // symbols does not request further collections right away
        struct ThrowOwner : SymbolOwner {
            void mark([[maybe_unused]] SymbolCollector &gc) const override {
                if (fail) {
                    throw std::runtime_error{"mark"};
                }
            }
            bool fail = true;
        };
        with_store([](SymbolStore &store) {
            auto owner = ThrowOwner{};
            store.gc_add_owner(owner);
            {
                auto lock = GCLock{store};
                auto shared_name = store.string("f");
                auto name = *shared_name;
                auto probe = [&] { return store.fun_find(name, SL{SymbolStore::num_ref(1)}, false).has_value(); };
                store.gc_configure(1, 2);
                std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(0)}, false);
                std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(1)}, false);
                // NOTE: the requested collection fails and the error is dropped
                store.gc_yield();
                REQUIRE(probe());
                owner.fail = false;
                std::ignore = store.fun_ref(name, SL{SymbolStore::num_ref(2)}, false);
                store.gc_yield();
                REQUIRE(probe());
                store.gc_configure(0, 0);
            }
            store.gc_del_owner(owner);
        });
    }
#endif
#ifndef __EMSCRIPTEN__
    SECTION("number stream") {
        // NOTE: creating a big number acquires it before another thread can
        // collect it
        auto store = make_symbol_store(true, true);
        auto done = std::atomic_bool{false};
        auto thread = std::thread{[&] {
            // NOTE: the mutex of the store is not fair and may let the
            // collecting thread starve the other one; bounding the number of
            // collections guarantees termination
            for (auto i = 0; i < 10000 && !done; ++i) {
                std::ignore = store->gc(false);
            }
        }};
        auto base = std::string{"1000000000000000000000"};
        for (auto i = 0; i < 1000; ++i) {
            auto str = base + std::to_string(i);
            auto num = store->num(Number(str.c_str()));
            CHECK(to_str(*num) == str);
        }
        done = true;
        thread.join();
    }
    SECTION("request stream") {
        // NOTE: smoke test with a thread requesting collections without pause
        auto store = make_symbol_store(true, true);
        auto done = std::atomic_bool{false};
        auto thread = std::thread{[&] {
            // NOTE: the mutex of the store is not fair and may let the
            // collecting thread starve the other one; bounding the number of
            // collections guarantees termination
            for (auto i = 0; i < 10000 && !done; ++i) {
                std::ignore = store->gc(false);
            }
        }};
        auto owner = VecOwner{*store};
        for (auto i = 0; i < 100; ++i) {
            auto lock = GCLock{*store};
            owner.syms().emplace_back(store->fun_ref(store->string_ref("f"), SL{SymbolStore::num_ref(i)}, false));
            store->gc_yield();
            CHECK(to_str(owner.syms().back()) == "f(" + std::to_string(i) + ")");
        }
        done = true;
        thread.join();
    }
#endif
}

// NOLINTEND(readability-magic-numbers)

} // namespace Test

} // namespace CppClingo
