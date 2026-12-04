#include <clingo/core/fstring.hh>

#include <catch2/catch_test_macros.hpp>

#include <string>

// NOLINTBEGIN(readability-magic-numbers)

namespace CppClingo::Test {

namespace {

//! Format a symbol with the given specification.
auto format(SymbolStore &store, Symbol sym, std::string_view str) -> std::optional<std::string> {
    auto spec = FormatSpec::build(store, str);
    REQUIRE(spec.has_value());
    auto buf = FormatBuffer{};
    if (!buf.append(sym, *spec)) {
        return std::nullopt;
    }
    return std::string{buf.view()};
}

} // namespace

TEST_CASE("format_spec_compare") {
    auto store = make_symbol_store(false, false);
    auto spec = [&](std::string_view str) { return FormatSpec::build(*store, str).value(); };
    REQUIRE(spec(":5") == spec(":5"));
    REQUIRE(spec(":5") < spec(":6"));
    REQUIRE(spec(":>5") != spec(":<5"));
    REQUIRE(spec("!r") != spec(""));
    REQUIRE((spec("!r") < spec("")) == (spec("") > spec("!r")));
    REQUIRE(spec(".a") != spec(".b"));
}

TEST_CASE("format_buffer") {
    auto store = make_symbol_store(false, false);
    auto num = store->num_ref(Number{42});
    auto str = SymbolStore::str_ref(store->string_ref("a\"b"));
    auto fun = store->fun_ref(store->string_ref("f"), std::initializer_list<Symbol>{num, str}, false);

    SECTION("numbers") {
        REQUIRE(format(*store, num, "") == "42");
        REQUIRE(format(*store, num, ":5") == "   42");
        REQUIRE(format(*store, num, ":<5") == "42   ");
        REQUIRE(format(*store, num, ":*^6") == "**42**");
        REQUIRE(format(*store, num, ":+") == "+42");
        REQUIRE(format(*store, store->num_ref(Number{-42}), ":0=5") == "-0042");
        REQUIRE(format(*store, num, ":#b") == "0b101010");
        REQUIRE(format(*store, store->num_ref(Number{1234567}), ":,") == "1,234,567");
    }
    SECTION("characters") {
        REQUIRE(format(*store, store->num_ref(Number{0x41}), ":c") == "A");
        REQUIRE(format(*store, store->num_ref(Number{0x3042}), ":c") == "あ");
        REQUIRE(!format(*store, store->num_ref(Number{0xD800}), ":c").has_value());
        REQUIRE(!format(*store, store->num_ref(Number{0x110000}), ":c").has_value());
    }
    SECTION("strings and terms") {
        REQUIRE(format(*store, str, "") == "a\"b");
        REQUIRE(format(*store, str, "!r") == "\"a\\\"b\"");
        REQUIRE(format(*store, fun, ":>10") == "f(42,\"a\\\"b\")");
        REQUIRE(format(*store, fun, ":>15") == "   f(42,\"a\\\"b\")");
    }
    SECTION("zero padding") {
        REQUIRE(format(*store, store->num_ref(Number{-3}), ":05") == "-0003");
        REQUIRE(format(*store, num, ":<05") == "42000");
        REQUIRE(format(*store, num, ":x^05") == "x42xx");
        REQUIRE(format(*store, str, ":06") == "a\"b000");
    }
    SECTION("zero padding and grouping") {
        auto n = store->num_ref(Number{1234});
        REQUIRE(format(*store, n, ":010,") == "00,001,234");
        REQUIRE(format(*store, n, ":08,") == "0,001,234");
        REQUIRE(format(*store, n, ":+010,") == "+0,001,234");
        REQUIRE(format(*store, n, ":*=10,") == "*****1,234");
        REQUIRE(format(*store, store->num_ref(Number{255}), ":#012_x") == "0x0_0000_00ff");
        REQUIRE(format(*store, store->num_ref(Number{-1234}), ":010_") == "-0_001_234");
    }
    SECTION("characters like numbers") {
        REQUIRE(format(*store, store->num_ref(Number{65}), ":05c") == "0000A");
        REQUIRE(format(*store, store->num_ref(Number{65}), ":=5c") == "    A");
        REQUIRE(!FormatSpec::build(*store, ":+c").has_value());
        REQUIRE(!FormatSpec::build(*store, ":#c").has_value());
    }
    SECTION("grouping") {
        REQUIRE(format(*store, store->num_ref(Number{2739128}), ":_o") == "1234_5670");
        REQUIRE(format(*store, store->num_ref(Number{255}), ":_b") == "1111_1111");
        REQUIRE(format(*store, store->num_ref(Number{1234567}), ":_") == "1_234_567");
        for (auto const *spec : {":,x", ":,b", ":,o", ":,X", ":_c", ":,c", ":_n", ":,n"}) {
            REQUIRE(!FormatSpec::build(*store, spec).has_value());
        }
    }
    SECTION("width in characters") {
        auto uml = SymbolStore::str_ref(store->string_ref("\u00e4b"));
        REQUIRE(format(*store, uml, ":>4") == "  \u00e4b");
        REQUIRE(format(*store, uml, ":^5") == " \u00e4b  ");
    }
    SECTION("number options for other symbols") {
        for (auto const *spec : {":x", ":c", ":d", ":+", ": ", ":#", ":,", ":_", ":=5"}) {
            REQUIRE(!format(*store, str, spec).has_value());
            REQUIRE(!format(*store, fun, spec).has_value());
        }
        REQUIRE(format(*store, str, ":s") == "a\"b");
        REQUIRE(format(*store, fun, ":-") == "f(42,\"a\\\"b\")");
    }
    SECTION("invalid characters") {
        REQUIRE(!format(*store, store->num_ref(Number{-5}), ":c").has_value());
    }
    SECTION("accessors") {
        REQUIRE(format(*store, fun, "[0]") == "42");
        REQUIRE(format(*store, fun, ".name") == "f");
        REQUIRE(!format(*store, fun, "[2]").has_value());
        REQUIRE(!format(*store, num, ".name").has_value());
        // accessors are identifiers like in the lexer; unknown ones fail when formatting
        REQUIRE(!format(*store, fun, ".foo2").has_value());
        REQUIRE(!format(*store, fun, "._a'B").has_value());
        REQUIRE(!FormatSpec::build(*store, ".Foo").has_value());
        REQUIRE(!FormatSpec::build(*store, "._").has_value());
    }
    SECTION("reuse") {
        auto buf = FormatBuffer{};
        buf.append("x=");
        REQUIRE(buf.append(num, FormatSpec{}));
        REQUIRE(buf.view() == "x=42");
        buf.reset();
        buf.append("y");
        REQUIRE(buf.view() == "y");
    }
}

} // namespace CppClingo::Test

// NOLINTEND(readability-magic-numbers)
