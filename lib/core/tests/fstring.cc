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
    SECTION("accessors") {
        REQUIRE(format(*store, fun, "[0]") == "42");
        REQUIRE(format(*store, fun, ".name") == "f");
        REQUIRE(!format(*store, fun, "[2]").has_value());
        REQUIRE(!format(*store, num, ".name").has_value());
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
