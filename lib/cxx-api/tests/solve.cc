#include <clingo/control.hh>
#include <clingo/core.hh>
#include <clingo/solve.hh>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "cbs.hh"

namespace Clingo::Test {

namespace {

class UCB : public SolveEventHandler {
  public:
    explicit UCB(std::vector<std::vector<Sum>> &bounds) : bounds_{&bounds} { bounds_->clear(); }

  private:
    void do_unsat(SumSpan lower_bound) override { bounds_->emplace_back(lower_bound.begin(), lower_bound.end()); }
    std::vector<std::vector<Sum>> *bounds_;
};

class ECB : public SolveEventHandler {
  public:
    explicit ECB(Library &lib) : lib_{&lib} {}

  private:
    auto do_model(Model model) -> bool override {
        auto sym = [&](std::string_view name) { return Function(*lib_, name, {}); };
        model.extend(std::array{sym("b"), sym("c")});
        return true;
    }
    Library *lib_;
};

} // namespace

TEST_CASE("solve basic", "[cxx][solve][basic]") {
    auto expected = std::vector<std::vector<std::string>>{{"a"}, {"b"}};
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};

    ctl.parse_string("1 { a; b } 1.");
    ctl.ground({{"base", {}}});

    auto models = std::vector<std::vector<std::string>>{};
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models == expected);
}

TEST_CASE("solve yield", "[cxx][solve][yield]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("1 { a; b } 1.");
    ctl.ground({{"base", {}}});

    auto models = std::vector<std::vector<std::string>>{};
    {
        auto mcb = MCB{models};
        auto hnd = ctl.start_solve();
        for (auto &it : hnd) {
            mcb.model(it);
        }
        REQUIRE(hnd.get().satisfiable());
    }
    std::ranges::sort(models);
    REQUIRE(models == std::vector<std::vector<std::string>>{{"a"}, {"b"}});
}

TEST_CASE("solve add clause", "[cxx][solve]") {
    // clauses added to models only apply to the current search
    class Clause : public SolveEventHandler {
      public:
        // NOTE: counts the models and the models after the first one that violate the clause
        Clause(ProgramLiteral lit, int &models, int &violated) : lit_{lit}, models_{&models}, violated_{&violated} {}

      private:
        auto do_model(Model model) -> bool override {
            if ((*models_)++ > 0 && !model.is_true(lit_)) {
                ++*violated_;
            }
            model.control().add_clause(std::initializer_list<ProgramLiteral>{lit_});
            return true;
        }
        ProgramLiteral lit_;
        int *models_;
        int *violated_;
    };
    auto lib = Library{};
    auto enum_mode = GENERATE(std::string_view{"--enum-mode=bt"}, std::string_view{"--enum-mode=record"});
    auto ctl = Control{lib, {"0", enum_mode}};
    ctl.parse_string("{ a; b }.");
    ctl.ground({{"base", {}}});
    auto bse = ctl.base();
    auto la = bse.get(parse_term(lib, "a"))->literal();
    for (int i = 0; i < 2; ++i) {
        auto models = 0;
        auto violated = 0;
        REQUIRE(ctl.solve({}, Clause{la, models, violated}).satisfiable());
        // NOTE: a model without a can only come first
        REQUIRE(violated == 0);
        REQUIRE(models >= 2);
        REQUIRE(models <= 3);
        REQUIRE(!bse.is_fact(la));
        auto all = std::vector<std::vector<std::string>>{};
        REQUIRE(ctl.solve({}, MCB{all}).satisfiable());
        REQUIRE(all.size() == 4);
    }
}

TEST_CASE("solve discard", "[cxx][solve]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a; b }. #minimize { 1: a; 1: b }.");
    ctl.ground({{"base", {}}});
    {
        // statements cannot be discarded while a solve handle is open
        auto hnd = ctl.start_solve({}, SolveFlags::yield);
        REQUIRE(hnd.model().has_value());
        REQUIRE_THROWS_AS(ctl.discard(DiscardType::minimize), std::logic_error);
    }
    ctl.discard(DiscardType::minimize);
    auto models = std::vector<std::vector<std::string>>{};
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models.size() == 4);
}

TEST_CASE("solve unknown assumption", "[cxx][solve]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a }.");
    ctl.ground({{"base", {}}});

    // the first search of a step introduces unknown atoms as false atoms
    REQUIRE(ctl.solve(std::initializer_list<ProgramLiteral>{7}).unsatisfiable());
    REQUIRE(ctl.solve(std::initializer_list<ProgramLiteral>{-7}).satisfiable());
    // later searches of the step reject other unknown atoms (clasp requires them to be known)
    REQUIRE_THROWS(ctl.solve(std::initializer_list<ProgramLiteral>{8}));
    // a new step introduces them again
    ctl.ground({});
    REQUIRE(ctl.solve(std::initializer_list<ProgramLiteral>{8}).unsatisfiable());
}

TEST_CASE("solve wait", "[cxx][solve][yield]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("1 { a; b } 1.");
    ctl.ground({{"base", {}}});

    // NOTE: without a search thread, waiting advances the search whatever
    // the timeout
    for (auto flags : {SolveFlags::empty, SolveFlags::yield}) {
        for (auto timeout : {0.0, 0.01}) {
            auto hnd = ctl.start_solve({}, flags);
            REQUIRE(hnd.wait(timeout));
            if (flags == SolveFlags::yield) {
                REQUIRE(hnd.model().has_value());
            }
            REQUIRE(hnd.get().satisfiable());
        }
    }
}

#ifndef __EMSCRIPTEN__
TEST_CASE("solve async", "[cxx][solve][async]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("1 { a; b } 1.");
    ctl.ground({{"base", {}}});

    auto models = std::vector<std::vector<std::string>>{};
    {
        auto hnd = ctl.start_solve({}, SolveFlags::async, MCB{models});
        while (!hnd.wait(0.01)) {
            // simulate doing something else
        }
        REQUIRE(hnd.get().satisfiable());
    }
    REQUIRE(models == std::vector<std::vector<std::string>>{{"a"}, {"b"}});
}

TEST_CASE("solve interrupt", "[cxx][solve][async]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a(1..64) }.");
    ctl.ground({{"base", {}}});

    // interrupt while a model is held
    {
        auto hnd = ctl.start_solve({}, SolveFlags::async | SolveFlags::yield);
        REQUIRE(hnd.model().has_value());
        hnd.interrupt();
        REQUIRE(hnd.get().interrupted());
    }
    // interrupt a running search
    {
        auto hnd = ctl.start_solve({}, SolveFlags::async);
        REQUIRE(!hnd.wait(0.01));
        hnd.interrupt();
        REQUIRE(hnd.get().interrupted());
    }
}

TEST_CASE("solve lock", "[cxx][solve][async]") {
    auto threads = GENERATE(std::string_view{"--parallel-mode=1"}, std::string_view{"--parallel-mode=4"});
    auto lib = Library{};
    auto ctl = Control{lib, {"0", threads}};
    ctl.parse_string("{ a; b; c; d }.");
    ctl.ground({{"base", {}}});

    auto models = std::vector<std::vector<std::string>>{};
    SECTION("async") {
        {
            auto hnd = ctl.start_solve({}, SolveFlags::async | SolveFlags::lock, MCB{models});
            // no event handler runs while the caller is outside of clingo
            auto seen = models.size();
            std::this_thread::sleep_for(std::chrono::milliseconds{50});
            REQUIRE(models.size() == seen);
            REQUIRE(hnd.get().satisfiable());
        }
        REQUIRE(models.size() == 16);
        // disabling the lock again releases it
        {
            auto hnd = ctl.start_solve({}, SolveFlags::async, MCB{models});
            REQUIRE(hnd.get().satisfiable());
        }
        REQUIRE(models.size() == 16);
    }
    SECTION("yield") {
        auto flags = GENERATE(SolveFlags::yield, SolveFlags::yield | SolveFlags::async);
        auto yielded = size_t{0};
        auto hnd = ctl.start_solve({}, flags | SolveFlags::lock, MCB{models});
        for ([[maybe_unused]] auto &mdl : hnd) {
            ++yielded;
            // no event handler runs while the caller is outside of clingo
            auto seen = models.size();
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
            REQUIRE(models.size() == seen);
        }
        REQUIRE(hnd.get().satisfiable());
        REQUIRE(yielded == 16);
    }
    SECTION("core") {
        // getting the core waits for the search, which needs the lock
        auto flags = GENERATE(SolveFlags::async, SolveFlags::yield, SolveFlags::async | SolveFlags::yield);
        auto hnd = ctl.start_solve({}, flags | SolveFlags::lock, MCB{models});
        REQUIRE(hnd.core().empty());
        REQUIRE(hnd.get().satisfiable());
        // in yield mode, the search only advances to the next model
        REQUIRE(models.size() == (flags == SolveFlags::async ? 16 : 1));
    }
    SECTION("active") {
        // the lock cannot change while a search may wait for it
        auto big = Control{lib, {"0", threads}};
        big.parse_string("{ a(1..64) }. #program p. c.");
        big.ground({{"base", {}}});
        {
            auto hnd = big.start_solve({}, SolveFlags::async | SolveFlags::lock, MCB{models});
            auto other = std::vector<std::vector<std::string>>{};
            REQUIRE_THROWS_AS(big.start_solve({}, SolveFlags::async, MCB{other}), std::logic_error);
            REQUIRE_THROWS_AS(big.ground({{"p", {}}}), std::logic_error);
            REQUIRE_THROWS_AS(big.backend(), std::logic_error);
            REQUIRE_THROWS_AS(big.parse_string("d."), std::logic_error);
            hnd.cancel();
            REQUIRE(hnd.get().interrupted());
        }
        big.ground({{"p", {}}});
    }
}
#endif

TEST_CASE("solve warnings", "[cxx][solve][warn]") {
    auto warnings = std::vector<std::string>{};
    auto outside = std::atomic<bool>{false};
    auto unlocked = std::atomic<int>{0};
    // NOTE: the output function is user code
    auto logger = Logger{[&](Message const &msg) {
        if (msg.code == MessageCode::warn) {
            unlocked += outside ? 1 : 0;
            warnings.emplace_back(msg.text);
        }
    }};
    auto lib = Library{};
    SECTION("configuration") {
        // clasp warns while the control object is configured
        auto ctl = Control{lib, {"--enum-mode=domRec"}, &logger};
        REQUIRE(warnings == std::vector<std::string>{"Reasoning mode requires domain heuristic and is ignored."});
    }
    SECTION("after lock-step") {
        // between calls, the caller holds the lock but warnings come from its
        // own calls
        auto ctl = Control{lib, {"0"}, &logger};
        ctl.parse_string("{ a }. #program p. b.");
        ctl.ground({{"base", {}}});
        REQUIRE(ctl.start_solve({}, SolveFlags::lock).get().satisfiable());
        ctl.config()["solve"]["enum_mode"] = "domRec";
        ctl.ground({{"p", {}}});
        REQUIRE(warnings == std::vector<std::string>{"Reasoning mode requires domain heuristic and is ignored."});
    }
    SECTION("solve") {
        // clasp warns while preparing the search, also in lock-step mode
        auto flags = GENERATE(SolveFlags::empty, SolveFlags::async | SolveFlags::lock);
#ifdef __EMSCRIPTEN__
        if (intersects(flags, SolveFlags::async)) {
            return;
        }
#endif
        auto ctl = Control{lib, {"--enum-mode=cautious", "0"}, &logger};
        ctl.parse_string("{ a; b }. #minimize { 1: a }.");
        ctl.ground({{"base", {}}});
        REQUIRE(warnings.empty());
        REQUIRE(ctl.start_solve({}, flags).get().satisfiable());
        REQUIRE(warnings.size() == 2);
        REQUIRE(warnings.front().starts_with("Consequences:"));
    }
#ifndef __EMSCRIPTEN__
    SECTION("solver threads") {
        // solver threads warn during the search; in lock-step mode, a warning
        // that cannot get the lock goes to stderr without calling the logger
        auto ctl = Control{lib, {"--parallel-mode=2,split", "--opt-strategy=usc", "0"}, &logger};
        ctl.parse_string("{ a; b; c }. #minimize { 1: a; 1: b }. :- not a, not b.");
        ctl.ground({{"base", {}}});
        for (auto i = 0; i < 5; ++i) {
            auto hnd = ctl.start_solve({}, SolveFlags::async | SolveFlags::lock);
            outside = true;
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
            outside = false;
            REQUIRE(hnd.get().satisfiable());
        }
        REQUIRE(unlocked == 0);
        REQUIRE(warnings.size() <= 5);
    }
#endif
}

TEST_CASE("solve assume", "[cxx][solve][assume]") {
    auto lib = Library{};
    auto threads = GENERATE(std::string_view{"--parallel-mode=1"}, std::string_view{"--parallel-mode=2"});
#ifdef __EMSCRIPTEN__
    if (threads != "--parallel-mode=1") {
        return;
    }
#endif
    auto ctl = Control{lib, {"0", threads}};
    ctl.parse_string("{a; b; c}. :- a, b.");
    ctl.ground({{"base", {}}});

    auto lit = [&](std::string_view name) { return ctl.base().get(Function(lib, name, {})).value().literal(); };

    auto assumptions = std::vector{lit("a"), lit("b"), lit("c")};
    {
        auto hnd = ctl.start_solve(assumptions);
        auto result = hnd.get();
        REQUIRE(result.unsatisfiable());
        auto core = hnd.core();
        REQUIRE(core.size() == 2);
        REQUIRE((std::ranges::find(core, assumptions[0]) != core.end() &&
                 std::ranges::find(core, assumptions[1]) != core.end()));
    }
    assumptions = std::vector{lit("a"), lit("c")};
    {
        auto models = std::vector<std::vector<std::string>>{};
        REQUIRE(ctl.solve(assumptions, MCB{models}).satisfiable());
        REQUIRE(models == std::vector<std::vector<std::string>>{{"a", "c"}});
    }
    // assumptions only apply to the solve call they are passed to
    {
        auto models = std::vector<std::vector<std::string>>{};
        REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
        REQUIRE(models.size() == 6);
    }
}

TEST_CASE("solve extend base", "[cxx][solve][extend][base]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("a.");
    ctl.ground({{"base", {}}});
    {
        auto hnd = ctl.start_solve({}, SolveFlags::empty, ECB{lib});
        REQUIRE(hnd.get().satisfiable());
        REQUIRE(hnd.last()->symbols(ShowFlags::theory).size() == 2);
        REQUIRE(hnd.last()->symbols(ShowFlags::shown).size() == 3);
        REQUIRE(hnd.last()->to_string() == "a, b, c");
    }
}

TEST_CASE("solve extend yield", "[cxx][solve][extend][yield]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("a.");
    ctl.ground({{"base", {}}});
    auto models = std::vector<std::vector<std::string>>{};
    {
        auto mcb = MCB{models};
        auto hnd = ctl.start_solve({}, SolveFlags::yield, ECB{lib});
        for (auto &&mdl : hnd) {
            mcb.model(mdl);
        }
        REQUIRE(hnd.get().satisfiable());
    }
    REQUIRE(models == std::vector<std::vector<std::string>>{{"a", "b", "c"}});
}

TEST_CASE("solve extend yield without handler", "[cxx][solve][extend][yield]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a; b }.");
    ctl.ground({{"base", {}}});
    auto hnd = ctl.start_solve({}, SolveFlags::yield);
    auto num = 0;
    for (auto mdl = hnd.model(); mdl.has_value(); hnd.resume(), mdl = hnd.model()) {
        // symbols added to a previous model do not carry over
        REQUIRE(mdl->symbols(ShowFlags::theory).empty());
        mdl->extend(std::array{Function(lib, "x", {})});
        ++num;
    }
    REQUIRE(num == 4);
}

TEST_CASE("solve active", "[cxx][solve][active]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a }. #program p. b.");
    ctl.ground({{"base", {}}});
    SECTION("finish") {
        // a search is active until it has delivered its finish event
        class Nested : public SolveEventHandler {
          public:
            explicit Nested(Control &ctl, int &rejected) : ctl_{&ctl}, rejected_{&rejected} {}

          private:
            void do_finish([[maybe_unused]] SolveResult result) noexcept override {
                try {
                    std::ignore = ctl_->start_solve({}, SolveFlags::empty);
                } catch (std::logic_error const &) {
                    ++*rejected_;
                } catch (...) {
                    // NOTE: any other error fails the test
                    *rejected_ -= 2;
                }
                try {
                    ctl_->ground({{"p", {}}});
                } catch (std::logic_error const &) {
                    ++*rejected_;
                } catch (...) {
                    // NOTE: any other error fails the test
                    *rejected_ -= 2;
                }
            }
            Control *ctl_;
            int *rejected_;
        };
        auto flags = GENERATE(SolveFlags::empty, SolveFlags::async);
#ifdef __EMSCRIPTEN__
        if (intersects(flags, SolveFlags::async)) {
            return;
        }
#endif
        auto rejected = 0;
        REQUIRE(ctl.start_solve({}, flags, Nested{ctl, rejected}).get().satisfiable());
        REQUIRE(rejected == 2);
    }
    SECTION("old handle") {
        // a finished handle has to be destroyed before the next step
        {
            auto hnd = ctl.start_solve({}, SolveFlags::empty);
            REQUIRE(hnd.get().satisfiable());
            REQUIRE_THROWS_AS(ctl.ground({{"p", {}}}), std::logic_error);
            REQUIRE_THROWS_AS(ctl.solve(), std::logic_error);
        }
        ctl.ground({{"p", {}}});
        auto models = std::vector<std::vector<std::string>>{};
        REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
        std::ranges::sort(models);
        REQUIRE(models == std::vector<std::vector<std::string>>{{"a", "b"}, {"b"}});
    }
}

#ifndef __EMSCRIPTEN__
TEST_CASE("solve last", "[cxx][solve][async]") {
    // asking for the last model during an asynchronous search leaves the model of a callback alone
    class Block : public SolveEventHandler {
      public:
        Block(std::atomic<bool> &entered, std::atomic<bool> &go, size_t &size)
            : entered_{&entered}, go_{&go}, size_{&size} {}

      private:
        auto do_model(Model model) -> bool override {
            *entered_ = true;
            while (!*go_) {
                std::this_thread::yield();
            }
            *size_ = model.symbols().size();
            return false;
        }
        std::atomic<bool> *entered_;
        std::atomic<bool> *go_;
        size_t *size_;
    };
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("a.");
    ctl.ground({{"base", {}}});
    auto entered = std::atomic<bool>{false};
    auto go = std::atomic<bool>{false};
    auto size = size_t{0};
    auto hnd = ctl.start_solve({}, SolveFlags::async, Block{entered, go, size});
    while (!entered) {
        std::this_thread::yield();
    }
    // NOTE: the callback is released before checking so that a failure cannot block the handle
    auto last = hnd.last().has_value();
    go = true;
    REQUIRE(!last);
    REQUIRE(hnd.get().satisfiable());
    REQUIRE(size == 1);
    REQUIRE(hnd.last().has_value());
}
#endif

TEST_CASE("solve error", "[cxx][solve][error]") {
    class Throw : public SolveEventHandler {
      private:
        auto do_model([[maybe_unused]] Model model) -> bool override { throw std::runtime_error{"model"}; }
    };
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a }.");
    ctl.ground({{"base", {}}});
    auto flags =
        GENERATE(SolveFlags::empty, SolveFlags::yield, SolveFlags::async, SolveFlags::yield | SolveFlags::async);
#ifdef __EMSCRIPTEN__
    if (intersects(flags, SolveFlags::async)) {
        return;
    }
#endif
    // the error of the callback stops the search and leaves the control usable
    if (flags == SolveFlags::empty) {
        REQUIRE_THROWS(ctl.start_solve({}, flags, Throw{}));
    } else {
        auto hnd = ctl.start_solve({}, flags, Throw{});
        if (intersects(flags, SolveFlags::yield)) {
            REQUIRE_THROWS(hnd.model());
        }
        REQUIRE_THROWS(hnd.get());
    }
    auto models = std::vector<std::vector<std::string>>{};
    REQUIRE(ctl.solve({}, MCB{models}).satisfiable());
    REQUIRE(models.size() == 2);
}

TEST_CASE("solve stats error", "[cxx][solve][error]") {
    class Throw : public SolveEventHandler {
      public:
        explicit Throw(std::optional<SolveResult> &finished) : finished_{&finished} {}

      private:
        void do_stats([[maybe_unused]] Stats step, [[maybe_unused]] Stats accu) override {
            throw std::runtime_error{"stats"};
        }
        void do_finish(SolveResult result) noexcept override { *finished_ = result; }

        std::optional<SolveResult> *finished_;
    };
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{ a }.");
    ctl.ground({{"base", {}}});
    auto flags = GENERATE(SolveFlags::empty, SolveFlags::async);
#ifdef __EMSCRIPTEN__
    if (intersects(flags, SolveFlags::async)) {
        return;
    }
#endif
    // the finish event is delivered although the statistics callback failed,
    // whose error is reported by get
    auto finished = std::optional<SolveResult>{};
    auto hnd = ctl.start_solve({}, flags, Throw{finished});
    REQUIRE_THROWS(hnd.get());
    REQUIRE(finished.has_value());
    REQUIRE(finished->satisfiable());
}

TEST_CASE("solve unsat", "[cxx][solve][unsat]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"--opt-str=usc,oll,0", "--stats=2"}};
    ctl.parse_string("1 { p(X); q(X) } 1 :- X=1..3. #minimize { 1,p,X: p(X); 1,q,X: q(X) }.");
    ctl.ground();
    auto bounds = std::vector<std::vector<Sum>>{};
    REQUIRE(ctl.solve({}, UCB{bounds}).satisfiable());
    REQUIRE(ctl.stats()["summary"]["lower"][0].value() == 3.0);
    REQUIRE(bounds == std::vector<std::vector<Sum>>{{1}, {2}, {3}});
}

TEST_CASE("solve consequence", "[cxx][solve][consequence]") {
    auto lib = Library{};
    auto ctl = Control(lib, {"--enum-mode=brave"});
    ctl.parse_string("a. 1 {b; c} 1. {d}. :- d, b. :- d, c.");
    ctl.ground();

    auto lit = [&, base = ctl.base()](std::string_view name) {
        return base.get(Function(lib, name, {})).value().literal();
    };
    auto a = lit("a");
    auto b = lit("b");
    auto c = lit("c");
    auto d = lit("d");
    {
        auto hnd = ctl.start_solve();
        auto it = hnd.begin();
        REQUIRE(it != hnd.end());
        auto n1 = b;
        auto n2 = c;
        if (it->is_true(c)) {
            std::swap(n1, n2);
        }
        REQUIRE(it->type() == ModelType::brave_consequences);
        REQUIRE(it->is_consequence(a) == true);
        REQUIRE(it->is_consequence(n1) == true);
        REQUIRE(!it->is_consequence(n2).has_value());
        REQUIRE(!it->is_consequence(d).has_value());
        REQUIRE(++it != hnd.end());
        REQUIRE(it->type() == ModelType::brave_consequences);
        REQUIRE(it->is_consequence(a) == true);
        REQUIRE(it->is_consequence(n1) == true);
        REQUIRE(it->is_consequence(n2) == true);
        REQUIRE(!it->is_consequence(d).has_value());
        REQUIRE(++it == hnd.end());
        REQUIRE(hnd.last().has_value());
        REQUIRE(hnd.last()->type() == ModelType::brave_consequences);
        REQUIRE(hnd.last()->is_consequence(a) == true);
        REQUIRE(hnd.last()->is_consequence(n1) == true);
        REQUIRE(hnd.last()->is_consequence(n2) == true);
        REQUIRE(hnd.last()->is_consequence(d) == false);
        REQUIRE(hnd.get().satisfiable());
    }
}

TEST_CASE("solve bug project", "[cxx][solve][project]") {
    auto lib = Library{};
    auto ctl = Control{lib};
    ctl.parse_string("c. { a(f(t)) }. d :- b. e(X) :- a(X). b :- c, e(f(X)). :- not b.");
    ctl.ground();
    auto models = std::vector<std::vector<std::string>>{};
    auto mcb = MCB{models};
    REQUIRE(ctl.solve({}, mcb).satisfiable());
    REQUIRE(models == std::vector<std::vector<std::string>>{{"a(f(t))", "b", "c", "d", "e(f(t))"}});
}

} // namespace Clingo::Test
