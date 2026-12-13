#include <clingo/ast.hh>
#include <clingo/control.hh>

#include <catch2/catch_test_macros.hpp>

namespace Clingo::Test {

auto ctx(std::string_view name, SymbolSpan params) -> SymbolVector {
    REQUIRE(params.size() == 1);
    REQUIRE(params[0].type() == SymbolType::number);
    if (name == "f") {
        return SymbolVector{Number(params[0].number() + 1)};
    }
    if (name == "g") {
        return SymbolVector{Number(params[0].number() - 1)};
    }
    return SymbolVector{};
}

TEST_CASE("control solve", "[cxx][control][solve]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    ctl.parse_string("{a(@f(1)); b(@g(1))}.");
    ctl.ground(std::nullopt, ctx);
    auto hnd = ctl.start_solve();
    auto mdls = std::vector<std::string>{};
    for (auto mdl : hnd) {
        auto oss = std::ostringstream{};
        auto syms = mdl.symbols();
        std::ranges::sort(syms);
        for (auto const &sym : syms) {
            oss << sym << " ";
        }
        mdls.emplace_back(oss.str());
        if (!mdls.back().empty()) {
            mdls.back().pop_back();
        }
    }
    std::ranges::sort(mdls);
    REQUIRE(mdls == std::vector<std::string>{"", "a(2)", "a(2) b(0)", "b(0)"});
    REQUIRE(hnd.get().satisfiable());
}

TEST_CASE("control ground", "[cxx][control][ground]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"--convert=text"}};

    ctl.parse_string("a.");
    ctl.ground({{"base", {}}});
    ctl.parse_string("#program acid(k). b(k).");
    auto parts = PartVector{};
    for (int i = 0; i < 5; ++i) {
        parts.push_back({"acid", {Number(i)}});
    }
    ctl.ground(parts);

    auto prg = AST::Program{lib};
    prg.add(AST::parse(lib, "#program parse."));
    prg.add(AST::parse(lib, "c :- a."));
    ctl.join(prg);
    ctl.ground({{"parse", {}}});
    constexpr auto res = R"(a.
#show a/0.
#show.
b(0).
b(1).
b(2).
b(3).
b(4).
#show b/1.
c.
#show c/0.
)";
    REQUIRE(ctl.buffer() == res);
    ctl.buffer("");
    REQUIRE(ctl.buffer().empty());
    ctl.buffer("% comment\n");
    REQUIRE(ctl.buffer() == "% comment\n");
}

TEST_CASE("control ground", "[cxx][control][ground][context]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"--convert=text"}};

    auto ctx = [&](std::string_view name, SymbolSpan args) -> SymbolVector {
        auto res = SymbolVector{};
        if (name == "fun" && args.size() == 1) {
            return {args.front(), Number(args.front().number() + 1)};
        }
        if (name == "gun" && args.size() == 1) {
            return {Number(args.front().number() + 1)};
        }
        return res;
    };

    ctl.parse_string("p(@fun(1)).");
    ctl.parse_string("q(@gun(2)).");
    ctl.parse_string("#show.");
    ctl.ground({{"base", {}}}, ctx);
    constexpr auto res = R"(p(1).
p(2).
q(3).
#show.
)";
    REQUIRE(ctl.buffer() == res);
}

TEST_CASE("control scheduled collection", "[cxx][control][gc]") {
    // NOTE: a collection scheduled from a callback while grounding runs at the
    // next instantiation and leaves the symbols in use intact
    auto lib = Library{};
    auto ctl = Control{lib, {"--convert=text"}};
    auto scheduled = 0;
    auto ctx = [&](std::string_view name, SymbolSpan args) -> SymbolVector {
        if (name == "f" && args.size() == 1) {
            if (!lib.collect_symbols()) {
                ++scheduled;
            }
            return {Function(lib, "g", {Function(lib, "h", {args.front()})})};
        }
        return {};
    };
    ctl.parse_string(R"(
        r(0). r(N+1) :- r(N), N < 3.
        p(@f(N)) :- r(N).
        #show p/1.)");
    ctl.ground({{"base", {}}}, ctx);
    REQUIRE(scheduled == 4);
    REQUIRE(ctl.buffer() == "r(0).\nr(1).\nr(2).\nr(3).\n"
                            "p(g(h(0))).\np(g(h(1))).\np(g(h(2))).\np(g(h(3))).\n"
                            "#show p/1.\n#show.\n");
    // NOTE: nothing uses the library's symbols anymore
    REQUIRE(lib.collect_symbols());
}

class TestGroundEventHandler : public GroundEventHandler {
    auto do_callable(std::string_view name, size_t args) -> bool override { return name == "fun" && args == 1; }
    auto do_call([[maybe_unused]] Location const &loc, [[maybe_unused]] std::string_view name, SymbolSpan args)
        -> SymbolVector override {
        return {Number(args.front().number() + 1)};
    }
    void do_finish([[maybe_unused]] GroundResult result) noexcept override {}
};

#ifndef __EMSCRIPTEN__
// NOTE: somehow this fails with emscripten
TEST_CASE("control start_ground value", "[cxx][control][start_ground]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"--convert=text"}};

    ctl.parse_string("#show.");
    ctl.parse_string("p(@fun(1)).");
    auto hnd = ctl.start_ground({{"base", {}}}, TestGroundEventHandler());
    auto res = hnd.get();
    constexpr auto grd = R"(p(2).
#show.
)";
    REQUIRE(res == GroundResult::ok);
    REQUIRE(ctl.buffer() == grd);
}

TEST_CASE("control start_ground ref", "[cxx][control][start_ground]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"--convert=text"}};

    ctl.parse_string("#show.");
    ctl.parse_string("p(@fun(1)).");
    TestGroundEventHandler handler;
    auto hnd = ctl.start_ground({{"base", {}}}, std::ref(handler));
    auto res = hnd.get();
    constexpr auto grd = R"(p(2).
#show.
)";
    REQUIRE(res == GroundResult::ok);
    REQUIRE(ctl.buffer() == grd);
}

TEST_CASE("control start_ground interrupt", "[cxx][control][start_ground]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"--convert=text"}};

    ctl.parse_string("#show.");
    ctl.parse_string("p(0).");
    ctl.parse_string("p(X+1) :- p(X).");
    auto hnd = ctl.start_ground({{"base", {}}});
    REQUIRE(!hnd.wait(0.1));
    hnd.cancel();
    auto res = hnd.get();
    REQUIRE(res == GroundResult::interrupted);
    // the partially grounded program can neither be grounded nor solved
    REQUIRE_THROWS_AS(ctl.ground(), std::logic_error);
    REQUIRE_THROWS_AS(ctl.solve(), std::logic_error);
}
#endif

TEST_CASE("control ground result", "[cxx][control][ground]") {
    auto lib = Library{};
    auto ctl = Control{lib};
    ctl.parse_string("a.");
    REQUIRE(ctl.ground() == GroundResult::ok);
    ctl.parse_string("#program p. :- a.");
    REQUIRE(ctl.ground({{"p", {}}}) == GroundResult::unsatisfiable);
    // an unsatisfiable program stays unsatisfiable
    REQUIRE(ctl.ground() == GroundResult::unsatisfiable);
    REQUIRE(ctl.solve().unsatisfiable());
}

TEST_CASE("control ground error", "[cxx][control][ground]") {
    auto lib = Library{};
    auto ctl = Control{lib};
    ctl.parse_string("p(@fail()).");
    auto fail = []([[maybe_unused]] std::string_view name, [[maybe_unused]] SymbolSpan args) -> SymbolVector {
        throw std::runtime_error{"fail"};
    };
    REQUIRE_THROWS_AS(ctl.ground({{"base", {}}}, fail), std::runtime_error);
    // grounding that failed leaves the program partially grounded
    REQUIRE_THROWS_AS(ctl.ground(), std::logic_error);
    REQUIRE_THROWS_AS(ctl.solve(), std::logic_error);
    REQUIRE_THROWS_AS(ctl.backend(), std::logic_error);
}

TEST_CASE("control incmode", "[cxx][control][incmode]") {
    auto lib = Library{};
    auto ctl = Control{lib, {"0"}};
    constexpr auto prg = R"(#include <incmode>.

#program base.

{a;b;c}.

#program step(k).

{ c(k) }.
q(k) :- c(k).

#program check(k).

:- not c(3), query(k).
)";
    ctl.parse_string(prg);
    ctl.main();
    auto c3 = Function(lib, "c", {Number(3)});
    {
        size_t n = 0;
        for (auto hnd = ctl.start_solve(); auto &&mdl : hnd) {
            REQUIRE(mdl.contains(c3));
            ++n;
        }
        REQUIRE(n == 32);
    }
}

} // namespace Clingo::Test
