#include <clingo/control.hh>
#include <clingo/propagate.hh>
#include <clingo/script.hh>
#include <clingo/theory.hh>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>

namespace Clingo::Test {

namespace {

struct Data {
    Library lib;
    bool prepared = false;
    bool registered = false;
    size_t models = 0;

    [[nodiscard]] auto sym(int number) const -> Symbol { return Function(lib, "a", {Number(number)}); }
};

struct TestTheory {
    static auto info([[maybe_unused]] void *self, clingo_string_t *name, int *major, int *minor, int *revision,
                     clingo_string_t *hash) -> bool {
        name->data = "TestTheory";
        name->size = std::strlen(name->data);
        *major = 1;
        *minor = 0;
        *revision = 0;
        hash->data = "deadbeef";
        hash->size = std::strlen(hash->data);
        return true;
    }
    static void destroy(void *self) { std::ignore = std::unique_ptr<Data>{static_cast<Data *>(self)}; }
    static auto register_theory([[maybe_unused]] void *self, [[maybe_unused]] clingo_control_t *control) -> bool {
        auto *data = static_cast<Data *>(self);
        data->registered = true;
        return true;
    }
    static auto rewrite_ast([[maybe_unused]] void *self, clingo_ast_t *statement, clingo_theory_ast_callback_t callback,
                            void *data) -> bool {
        return callback(statement, data);
    }
    static auto prepare(void *self, [[maybe_unused]] clingo_control_t *control) -> bool {
        auto *data = static_cast<Data *>(self);
        data->prepared = true;
        return true;
    }
    static auto register_options([[maybe_unused]] void *self, [[maybe_unused]] clingo_options_t *options) -> bool {
        // NOTE: somewhat hard to test but also not very important
        return true;
    }
    static auto validate_options([[maybe_unused]] void *self) -> bool {
        // NOTE: somewhat hard to test but also not very important
        return true;
    }
    static auto on_model([[maybe_unused]] void *self, clingo_model_t *model) -> bool {
        CLINGO_TRY {
            auto *data = static_cast<Data *>(self);
            ++data->models;
            auto mdl = Model{model};
            mdl.extend(std::to_array({Number(42)}));
        }
        CLINGO_CATCH;
    }
    static auto on_stats([[maybe_unused]] void *self, clingo_stats_t *stats) -> bool {
        CLINGO_TRY {
            uint64_t root = 0;
            Detail::handle_error(clingo_stats_root(stats, &root));
            auto st = Stats{stats, root};
            auto step = st.map().insert(Clingo::stats_step_root(), StatsType::map).map();
            step.insert("test_key", StatsType::value).value(3.14);
        }
        CLINGO_CATCH;
    }
    static auto lookup_symbol(void *self, clingo_symbol_t symbol, size_t *index, bool *found) -> bool {
        CLINGO_TRY {
            auto *data = static_cast<Data *>(self);
            if (data->sym(1) == Symbol{symbol, true}) {
                *index = 0;
                *found = true;
            } else if (data->sym(2) == Symbol{symbol, true}) {
                *index = 1;
                *found = true;
            } else if (data->sym(3) == Symbol{symbol, true}) {
                *index = 2;
                *found = true;
            } else {
                *found = false;
            }
        }
        CLINGO_CATCH;
    }
    static auto assignment_next([[maybe_unused]] void *self, [[maybe_unused]] uint32_t thread_id, bool *init,
                                size_t *index, bool *has_value) -> bool {
        CLINGO_TRY {
            if (std::exchange(*init, false)) {
                *index = 0;
            } else {
                ++*index;
            }
            *has_value = *index < 3;
        }
        CLINGO_CATCH;
    }
    static auto assignment_get_value(void *self, [[maybe_unused]] uint32_t thread_id, size_t index,
                                     clingo_symbol_t *symbol, clingo_theory_value_t *value, bool *has_value) -> bool {
        CLINGO_TRY {
            auto *data = static_cast<Data *>(self);
            auto sym = Symbol();
            // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
            if (index == 0) {
                sym = data->sym(1);
                value->int_number = 1;
                value->type = clingo_theory_value_type_int;
                *has_value = true;
            } else if (index == 1) {
                sym = data->sym(2);
                value->double_number = 3.14;
                value->type = clingo_theory_value_type_double;
                *has_value = true;
            } else if (index == 2) {
                sym = data->sym(3);
                auto val = Function(data->lib, "f", {Number(1)});
                value->symbol = c_cast(val);
                clingo_symbol_acquire(value->symbol);
                value->type = clingo_theory_value_type_symbol;
                *has_value = true;
            }
            // NOLINTEND(cppcoreguidelines-pro-type-union-access)
            *symbol = c_cast(sym);
            clingo_symbol_acquire(*symbol);
        }
        CLINGO_CATCH;
    }

    static auto create(clingo_lib_t *lib, clingo_theory_t *theory) -> bool {
        CLINGO_TRY {
            auto data = std::make_unique<Data>(Library{lib, true});
            *theory = clingo_theory_t{
                info,          destroy,          register_theory,      rewrite_ast,    prepare,
                nullptr,       register_options, validate_options,     on_model,       on_stats,
                lookup_symbol, assignment_next,  assignment_get_value, data.release(),
            };
        }
        CLINGO_CATCH;
    }
};

struct Fixture : SolveEventHandler {
    Library lib;
    Control ctl{lib, {"0"}};
    Theory thy{lib, TestTheory::create};

    [[nodiscard]] auto sym(int number) const -> Symbol { return Function(lib, "a", {Number(number)}); }

    auto do_model(Model model) -> bool override {
        thy.model(model);
        auto m_syms = model.symbols(ShowFlags::atoms);
        auto t_syms = model.symbols(ShowFlags::theory);
        REQUIRE(m_syms.size() == 1);
        REQUIRE(t_syms.size() == 1);
        REQUIRE(m_syms.front() == Clingo::Function(lib, "a"));
        REQUIRE(t_syms.front() == Number(42));
        auto vals = std::vector<TheoryAssignment::iterator::value_type>{};
        auto tass = thy.assignment(model.thread_id());
        for (auto const &val : tass) {
            vals.emplace_back(val);
        }
        REQUIRE(vals.size() == 3);
        REQUIRE(tass.lookup(sym(1)) == 0);
        REQUIRE(tass.lookup(sym(2)) == 1);
        REQUIRE(tass.lookup(sym(3)) == 2);
        // index 0
        REQUIRE(vals[0] == thy.assignment(model.thread_id()).at(0));
        REQUIRE(vals[0].first == sym(1));
        REQUIRE(std::get<int>(vals[0].second) == 1);
        // index 1
        REQUIRE(vals[1] == thy.assignment(model.thread_id()).at(1));
        REQUIRE(vals[1].first == sym(2));
        REQUIRE(std::get<double>(vals[1].second) == 3.14);
        // index 2
        REQUIRE(vals[2] == thy.assignment(model.thread_id()).at(2));
        REQUIRE(vals[2].first == sym(3));
        REQUIRE(std::get<Symbol>(vals[2].second) == Function(lib, "f", {Number(1)}));
        return true;
    }
    void do_stats(Stats step, Stats accu) override { thy.stats(step, accu); }
};

} // namespace

TEST_CASE_METHOD(Fixture, "theory", "[cxx][theory]") {
    auto *dta = static_cast<Data *>(c_cast(thy)->self);
    thy.register_theory(ctl);
    REQUIRE(dta->registered);
    thy.rewrite(lib, ctl, "a.");
    ctl.ground();
    thy.prepare(ctl);
    REQUIRE(dta->prepared);
    REQUIRE(ctl.solve({}, std::ref(*this)).satisfiable());
    REQUIRE(dta->models == 1);
    REQUIRE(ctl.stats()[Clingo::stats_step_root()]["test_key"].value() == 3.14);
}

namespace {

using Log = std::vector<std::string>;

//! A theory recording calls and forwarding them to configurable functions.
//!
//! It extends each model with the number 42.
struct Recorder {
    Log log;
    std::function<void(Control const &)> prepare;
    std::function<void(Model)> model;
    std::function<void()> stats;
    std::function<bool(Control const &)> solve;

    static auto create([[maybe_unused]] clingo_lib_t *lib, clingo_theory_t *theory) -> bool {
        CLINGO_TRY {
            *theory = clingo_theory_t{};
            theory->destroy = [](void *self) {
                std::ignore = std::unique_ptr<Recorder>{static_cast<Recorder *>(self)};
            };
            theory->prepare = [](void *self, clingo_control_t *control) -> bool {
                CLINGO_TRY {
                    auto &rec = *static_cast<Recorder *>(self);
                    rec.log.emplace_back("prepare");
                    if (rec.prepare) {
                        rec.prepare(Control{control, true});
                    }
                }
                CLINGO_CATCH;
            };
            theory->on_model = [](void *self, clingo_model_t *model) -> bool {
                CLINGO_TRY {
                    auto &rec = *static_cast<Recorder *>(self);
                    rec.log.emplace_back("model");
                    auto mdl = Model{model};
                    mdl.extend(std::to_array({Number(42)}));
                    if (rec.model) {
                        rec.model(mdl);
                    }
                }
                CLINGO_CATCH;
            };
            theory->on_stats = [](void *self, [[maybe_unused]] clingo_stats_t *stats) -> bool {
                CLINGO_TRY {
                    auto &rec = *static_cast<Recorder *>(self);
                    rec.log.emplace_back("stats");
                    if (rec.stats) {
                        rec.stats();
                    }
                }
                CLINGO_CATCH;
            };
            theory->solve = [](void *self, clingo_control_t *control, bool *handled) -> bool {
                CLINGO_TRY {
                    auto &rec = *static_cast<Recorder *>(self);
                    rec.log.emplace_back("solve");
                    *handled = rec.solve && rec.solve(Control{control, true});
                }
                CLINGO_CATCH;
            };
            theory->self = std::make_unique<Recorder>().release();
        }
        CLINGO_CATCH;
    }
};

//! A script with a configurable main function.
class MainScript : public Script {
  public:
    explicit MainScript(std::function<void(Control const &)> fun) : fun_{std::move(fun)} {}

  private:
    void do_execute([[maybe_unused]] std::string_view code) override {}
    auto do_call([[maybe_unused]] Library &lib, [[maybe_unused]] std::string_view name,
                 [[maybe_unused]] SymbolSpan arguments) -> SymbolVector override {
        return {};
    }
    auto do_callable(std::string_view name, size_t arguments) -> bool override {
        return name == "main" && arguments == 0;
    }
    void do_main([[maybe_unused]] Library &lib, Control const &ctl) override { fun_(ctl); }
    auto do_name() -> std::string_view override { return "test"; }
    auto do_version() -> std::string_view override { return "1"; }

    std::function<void(Control const &)> fun_;
};

//! An event handler checking that models have been extended by the theory.
struct LogHandler : SolveEventHandler {
    LogHandler(Log &log, bool goon) : log{&log}, goon{goon} {}
    auto do_model(Model model) -> bool override {
        REQUIRE(model.symbols(ShowFlags::theory) == SymbolVector{Number(42)});
        log->emplace_back("handler model");
        return goon;
    }
    void do_stats([[maybe_unused]] Stats step, [[maybe_unused]] Stats accu) override {
        log->emplace_back("handler stats");
    }
    Log *log;
    bool goon;
};

struct MainFixture {
    Library lib;
    Control ctl{lib, {"0"}};
    Theory thy{lib, Recorder::create};
    Recorder &rec = *static_cast<Recorder *>(c_cast(thy)->self);

    void script(std::function<void(Control const &)> fun) const {
        register_script(lib, std::make_unique<MainScript>(std::move(fun)));
    }
};

} // namespace

TEST_CASE_METHOD(MainFixture, "theory main", "[cxx][theory][main]") {
    ctl.parse_string("{a}.");
    SECTION("default") {
        // the program is grounded when the theory is prepared
        rec.prepare = [this](Control const &ctl) { REQUIRE(ctl.base().contains(Function(lib, "a"))); };
        ctl.main(thy);
        REQUIRE(rec.log == Log{"solve", "prepare", "model", "model", "stats"});
    }
    SECTION("only used while running") {
        ctl.main(thy);
        rec.log.clear();
        REQUIRE(ctl.solve().satisfiable());
        // the program is already ground
        ctl.parts(PartSpan{});
        ctl.main();
        REQUIRE(rec.log.empty());
        ctl.main(thy);
        REQUIRE(rec.log == Log{"solve", "prepare", "model", "model", "stats"});
    }
    SECTION("prepare changes configuration and program") {
        rec.prepare = [](Control const &ctl) {
            ctl.parse_string("#program ext. b. c.");
            ctl.ground({{"ext", {}}});
            ctl.config()["solve"]["models"] = "1";
        };
        rec.model = [this](Model const &mdl) { REQUIRE(mdl.contains(Function(lib, "b"))); };
        ctl.main(thy);
        REQUIRE(rec.log == Log{"solve", "prepare", "model", "stats"});
    }
    SECTION("other modes") {
        rec.solve = []([[maybe_unused]] Control const &ctl) -> bool { throw std::logic_error("unexpected"); };
        for (auto const *mode : {
                 "--mode=parse",
                 "--mode=rewrite",
                 "--convert=text",
                 "--convert=aspif",
                 "--convert=smodels",
                 "--convert=reify",
             }) {
            auto oth = Control{lib, {mode}};
            oth.parse_string("{a}.");
            oth.main(thy);
            REQUIRE(rec.log.empty());
        }
    }
#ifndef __EMSCRIPTEN__
    SECTION("threads") {
        auto par = Control{lib, {"0", "--parallel-mode=4"}};
        par.parse_string("{a(1..6)}.");
        par.main(thy);
        REQUIRE(std::ranges::count(rec.log, "model") == 64);
        REQUIRE(std::ranges::count(rec.log, "prepare") == 1);
        REQUIRE(std::ranges::count(rec.log, "stats") == 1);
    }
#endif
}

TEST_CASE("theory main propagator", "[cxx][theory][main]") {
    // theories register their propagators when they are prepared
    struct Fail : Propagator {
        void do_init([[maybe_unused]] Assignment assignment, PropagateInit init) override {
            std::ignore = init.add_clause({});
            ++calls;
        }
        size_t calls = 0;
    };
    MainFixture fix;
    auto single = GENERATE(false, true);
    auto ctl = single ? Control{fix.lib, {"0", "--single-shot"}} : fix.ctl;
    auto prop = Fail{};
    fix.rec.prepare = [&prop](Control const &ctl) { ctl.register_propagator(std::ref(prop)); };
    ctl.parse_string("{a}.");
    ctl.main(fix.thy);
    REQUIRE(prop.calls == 1);
    REQUIRE(fix.rec.log == Log{"solve", "prepare", "stats"});
}

TEST_CASE("theory main optional callbacks", "[cxx][theory][main]") {
    auto lib = Library{};
    auto ctl = Control{lib};
    auto thy = Theory{lib, []([[maybe_unused]] clingo_lib_t *lib, clingo_theory_t *theory) -> bool {
                          *theory = clingo_theory_t{};
                          return true;
                      }};
    thy.register_theory(ctl);
    thy.rewrite(lib, ctl, "a.");
    thy.prepare(ctl);
    thy.validate_options();
    REQUIRE_THROWS_AS(thy.name(), std::logic_error);
    REQUIRE_THROWS_AS(thy.version(), std::logic_error);
    REQUIRE_THROWS_AS(thy.commit_hash(), std::logic_error);
    REQUIRE_THROWS_AS(thy.assignment(0).begin(), std::logic_error);
    REQUIRE_THROWS_AS(thy.assignment(0).at(0), std::logic_error);
    REQUIRE_THROWS_AS(thy.assignment(0).lookup(Number(1)), std::logic_error);
    ctl.main(thy);
    REQUIRE(ctl.base().contains(Function(lib, "a")));
}

TEST_CASE_METHOD(MainFixture, "theory main incmode", "[cxx][theory][main][incmode]") {
    rec.solve = []([[maybe_unused]] Control const &ctl) -> bool { throw std::logic_error("unexpected"); };
    ctl.parse_string(R"(#include <incmode>.
#program step(k).
p(k).
#program check(k).
:- not p(2), query(k).
)");
    ctl.main(thy);
    REQUIRE(rec.log == Log{"prepare", "stats", "prepare", "stats", "prepare", "model", "stats"});
}

TEST_CASE_METHOD(MainFixture, "theory main script", "[cxx][theory][main][script]") {
    ctl.parse_string("{a}.");
    SECTION("handler") {
        script([this](Control const &ctl) {
            ctl.ground();
            REQUIRE(ctl.solve({}, LogHandler{rec.log, true}).satisfiable());
            REQUIRE(ctl.solve({}, LogHandler{rec.log, false}).satisfiable());
        });
        ctl.main(thy);
        REQUIRE(rec.log == Log{
                               "prepare",
                               "model",
                               "handler model",
                               "model",
                               "handler model",
                               "stats",
                               "handler stats",
                               "prepare",
                               "model",
                               "handler model",
                               "stats",
                               "handler stats",
                           });
    }
    SECTION("yield") {
        script([](Control const &ctl) {
            ctl.ground();
            size_t n = 0;
            for (auto hnd = ctl.start_solve(); auto &&mdl : hnd) {
                REQUIRE(mdl.symbols(ShowFlags::theory) == SymbolVector{Number(42)});
                ++n;
            }
            REQUIRE(n == 2);
        });
        ctl.main(thy);
        REQUIRE(rec.log == Log{"prepare", "model", "model", "stats"});
    }
    SECTION("nested main") {
        auto pass = GENERATE(false, true);
        script([this, pass](Control const &ctl) {
            if (pass) {
                ctl.main(thy);
            } else {
                ctl.main();
            }
            REQUIRE(rec.log == Log{"solve", "prepare", "model", "model", "stats"});
            // the theory is still in use
            REQUIRE(ctl.solve().satisfiable());
        });
        ctl.main(thy);
        REQUIRE(rec.log == Log{"solve", "prepare", "model", "model", "stats", "prepare", "model", "model", "stats"});
    }
    SECTION("nested main with different theory") {
        auto oth = Theory{lib, Recorder::create};
        script([&oth](Control const &ctl) { ctl.main(oth); });
        REQUIRE_THROWS_WITH(ctl.main(thy), Catch::Matchers::ContainsSubstring("different solve hook"));
        REQUIRE(rec.log.empty());
    }
    SECTION("nested main with copied theory") {
        script([this](Control const &ctl) {
            auto copy = *c_cast(thy);
            Detail::handle_error(clingo_control_main(c_cast(ctl), &copy));
        });
        ctl.main(thy);
        REQUIRE(rec.log == Log{"solve", "prepare", "model", "model", "stats"});
    }
#ifndef __EMSCRIPTEN__
    SECTION("handle outliving main") {
        auto hnd = std::optional<SolveHandle>{};
        script([&hnd](Control const &ctl) {
            ctl.ground();
            hnd.emplace(ctl.start_solve({}, SolveFlags::yield | SolveFlags::async));
        });
        ctl.main(thy);
        size_t n = 0;
        for (auto &&mdl : *hnd) {
            REQUIRE(mdl.symbols(ShowFlags::theory) == SymbolVector{Number(42)});
            ++n;
        }
        REQUIRE(n == 2);
        REQUIRE(hnd->get().satisfiable());
        REQUIRE(rec.log == Log{"prepare", "model", "model", "stats"});
    }
#endif
}

TEST_CASE_METHOD(MainFixture, "theory main search", "[cxx][theory][main][solve]") {
    // minimize the number of atoms by adding bounds until the program is unsatisfiable
    ctl.parse_string(R"({a(1..3)}. :- not a(1), not a(2).
#program bound(b).
:- #count { X: a(X) } >= b.
)");
    auto bound = std::optional<int>{};
    auto active = false;
    rec.model = [&bound](Model const &mdl) { bound = static_cast<int>(mdl.symbols(ShowFlags::atoms).size()); };
    // the search cannot be used for other solve calls
    rec.prepare = [&active]([[maybe_unused]] Control const &ctl) {
        if (!active) {
            throw std::runtime_error("custom search expected");
        }
    };
    rec.solve = [&](Control const &ctl) {
        active = true;
        // NOTE: each step decreases the bound
        auto sat = true;
        for (size_t i = 0; sat && i < 4; ++i) {
            sat = ctl.solve().satisfiable();
            if (sat) {
                ctl.ground({{"bound", {Number(*bound)}}});
            }
        }
        REQUIRE_FALSE(sat);
        active = false;
        return true;
    };
    SECTION("default") {
        ctl.config()["solve"]["models"] = "1";
        ctl.main(thy);
        REQUIRE(bound == 1);
        REQUIRE(rec.log.front() == "solve");
        REQUIRE(std::ranges::count(rec.log, "solve") == 1);
        REQUIRE(std::ranges::count(rec.log, "prepare") == std::ranges::count(rec.log, "model") + 1);
        REQUIRE(std::ranges::count(rec.log, "stats") == std::ranges::count(rec.log, "prepare"));
    }
    SECTION("script") {
        script([](Control const &ctl) {
            ctl.ground();
            std::ignore = ctl.solve();
        });
        REQUIRE_THROWS_WITH(ctl.main(thy), Catch::Matchers::ContainsSubstring("custom search expected"));
        REQUIRE(rec.log == Log{"prepare"});
    }
    SECTION("incmode") {
        ctl.parse_string("#include <incmode>.");
        REQUIRE_THROWS_WITH(ctl.main(thy), Catch::Matchers::ContainsSubstring("custom search expected"));
        REQUIRE(rec.log == Log{"prepare"});
    }
}

TEST_CASE_METHOD(MainFixture, "theory main errors", "[cxx][theory][main][error]") {
    auto fail = [] { throw std::runtime_error("theory failed"); };
    ctl.parse_string("{a}.");
    SECTION("prepare") {
        rec.prepare = [&fail]([[maybe_unused]] Control const &ctl) { fail(); };
    }
    SECTION("prepare solves") {
        rec.prepare = [&fail](Control const &ctl) {
            REQUIRE_THROWS_AS(ctl.solve(), std::logic_error);
            fail();
        };
    }
    SECTION("prepare runs main") {
        rec.prepare = [&fail](Control const &ctl) {
            ctl.parts(PartSpan{});
            REQUIRE_THROWS_AS(ctl.main(), std::logic_error);
            fail();
        };
    }
    SECTION("model") {
        rec.model = [&fail]([[maybe_unused]] Model const &mdl) { fail(); };
    }
    SECTION("stats") {
        rec.stats = fail;
    }
    SECTION("solve") {
        rec.solve = [&fail]([[maybe_unused]] Control const &ctl) {
            fail();
            return true;
        };
    }
    REQUIRE_THROWS_WITH(ctl.main(thy), Catch::Matchers::ContainsSubstring("theory failed"));
    // the control is still usable and does not use the theory anymore
    rec.log.clear();
    REQUIRE(ctl.solve().satisfiable());
    REQUIRE(rec.log.empty());
}

} // namespace Clingo::Test
