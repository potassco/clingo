#include <clingo/core/number.hh>

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <random>
#include <string>
#include <vector>

// NOLINTBEGIN(readability-magic-numbers)

namespace CppClingo::Test {

TEST_CASE("number_construct") {
    Number a{1};
    Number b{2};
    Number c{"123456789012345678901234567890"};
    REQUIRE(a.as_int() == 1);
    REQUIRE(b.as_int() == 2);
    REQUIRE(a.as_string() == "1");
    REQUIRE(b.as_string() == "2");
    REQUIRE(c.as_string() == "123456789012345678901234567890");
    REQUIRE(c.as_int() == std::nullopt);
}

TEST_CASE("number_cross") {
    Number a{1};
    Number b{2};
    Number c{"123456789012345678901234567890"};

    // int + int
    REQUIRE(a + a == 2);
    REQUIRE(a + b == 3);
    REQUIRE(b + b == 4);
    // int + big
    REQUIRE((a + c).as_string() == "123456789012345678901234567891");
    // big + int
    REQUIRE((c + a).as_string() == "123456789012345678901234567891");
    // big + big
    REQUIRE((c + c).as_string() == "246913578024691357802469135780");
    // big - big = int
    REQUIRE((c - c).as_int() == 0);

    Number x = c;
    auto repr = Number::to_repr(x);
    auto res = Number::to_repr(std::move(x) + a);
    REQUIRE(res == repr);

    x = c;
    repr = Number::to_repr(x);
    res = Number::to_repr(a + std::move(x));
    REQUIRE(res == repr);

    x = c;
    Number y = c;
    repr = Number::to_repr(x);
    res = Number::to_repr(std::move(x) + std::move(y));
    REQUIRE(res == repr);
}

TEST_CASE("number_op") {
    auto big = Number{"123456789012345678901234567890"};
    // plus
    REQUIRE(Number{1} + Number(2) == 3);
    REQUIRE(big + Number{1} == Number("123456789012345678901234567891"));
    REQUIRE(Number{1} + big == Number("123456789012345678901234567891"));
    REQUIRE(big + big == Number("246913578024691357802469135780"));
    // minus
    REQUIRE(Number{1} - Number(2) == -1);
    REQUIRE(big - Number{1} == Number("123456789012345678901234567889"));
    REQUIRE(Number{1} - big == Number("-123456789012345678901234567889"));
    REQUIRE(big - big == Number("0"));
    // plus
    REQUIRE(Number{2} * Number(3) == 6);
    REQUIRE(big * Number{3} == Number("370370367037037036703703703670"));
    REQUIRE(Number{3} * big == Number("370370367037037036703703703670"));
    REQUIRE(big * big == Number("15241578753238836750495351562536198787501905199875019052100"));
    // div
    REQUIRE(Number{1} / Number(2) == 0);
    REQUIRE(Number{-1} / Number(-2) == 0);
    REQUIRE(Number{1} / Number(-2) == -1);
    REQUIRE(Number{-1} / Number(2) == -1);
    REQUIRE(Number{1} / big == 0);
    REQUIRE(Number{-1} / big == -1);
    REQUIRE(-big / (big + Number{1}) == -1);
    REQUIRE(big / (-big - Number{1}) == -1);
    REQUIRE(-big / (-big - Number{1}) == 0);
    REQUIRE(big / (big + Number{1}) == 0);
    REQUIRE_THROWS(Number{1} / Number(0));
    REQUIRE_THROWS(Number{0} / Number(0));
    // mod
    REQUIRE(Number{1} % Number(2) == 1);
    REQUIRE(Number{-1} % Number(-2) == -1);
    REQUIRE(Number{1} % Number(-2) == -1);
    REQUIRE(Number{-1} % Number(2) == 1);
    REQUIRE(Number{1} % big == 1);
    REQUIRE(Number{-1} % big == Number("123456789012345678901234567889"));
    auto z = -big % (big + Number{1});
    REQUIRE(-big % (big + Number{1}) == 1);
    REQUIRE(big % (-big - Number{1}) == -1);
    REQUIRE(-big % (-big - Number{1}) == Number("-123456789012345678901234567890"));
    REQUIRE(big % (big + Number{1}) == Number("123456789012345678901234567890"));
    REQUIRE_THROWS(Number{1} % Number(0));
    REQUIRE_THROWS(Number{0} % Number(0));
    // unary minus
    REQUIRE(-Number{std::numeric_limits<int32_t>::min()} == Number("2147483648"));
    REQUIRE(-Number{2} == -2);
    REQUIRE(-Number{-2} == 2);
    REQUIRE(-Number{big} == Number("-123456789012345678901234567890"));
    // complement
    REQUIRE(~Number{0} == (~0));
    REQUIRE(~Number{-10} == (~(-10)));
    REQUIRE(~Number{10} == (~10));
    REQUIRE(~Number{std::numeric_limits<int32_t>::min()} == std::numeric_limits<int32_t>::max());
    REQUIRE(~Number{std::numeric_limits<int32_t>::max()} == std::numeric_limits<int32_t>::min());
    REQUIRE(~Number{big} == Number("-123456789012345678901234567891"));
    REQUIRE(~(-Number{big}) == Number("123456789012345678901234567889"));
    // binary and
    REQUIRE((Number(25786) & Number(14952)) == 8232);
    REQUIRE((Number(25786) & Number(-14952)) == 17560);
    REQUIRE((Number(-25786) & Number(14952)) == 6720);
    REQUIRE((Number(big) & (Number(big) * 3)) == Number("43532284884637414222710243410"));
    REQUIRE((-Number(big) & (Number(big) * 3)) == Number("326838082152399622480993460262"));
    REQUIRE((Number(big) & (-Number(big) * 3)) == Number("79924504127708264678524324482"));
    REQUIRE((Number(big) & 25786) == Number("146"));
    REQUIRE((Number(big) & -25786) == Number("123456789012345678901234567746"));
    // binary or
    REQUIRE((Number(25786) | Number(14952)) == 32506);
    REQUIRE((Number(25786) | Number(-14952)) == -6726);
    REQUIRE((Number(-25786) | Number(14952)) == -17554);
    REQUIRE((Number(big) | (Number(big) * 3)) == Number("450294871164745301382228028150"));
    REQUIRE((-Number(big) | (Number(big) * 3)) == Number("-79924504127708264678524324482"));
    REQUIRE((Number(big) | (-Number(big) * 3)) == Number("-326838082152399622480993460262"));
    REQUIRE((Number(big) | 25786) == Number("123456789012345678901234593530"));
    REQUIRE((Number(big) | -25786) == Number("-25642"));
    // binary xor
    REQUIRE((Number(25786) ^ Number(14952)) == 24274);
    REQUIRE((Number(25786) ^ Number(-14952)) == -24286);
    REQUIRE((Number(-25786) ^ Number(14952)) == -24274);
    REQUIRE((Number(big) ^ (Number(big) * 3)) == Number("406762586280107887159517784740"));
    REQUIRE((-Number(big) ^ (Number(big) * 3)) == Number("-406762586280107887159517784744"));
    REQUIRE((Number(big) ^ (-Number(big) * 3)) == Number("-406762586280107887159517784744"));
    REQUIRE((Number(big) ^ 25786) == Number("123456789012345678901234593384"));
    REQUIRE((Number(big) ^ -25786) == Number("-123456789012345678901234593388"));
    // exponentiation
    REQUIRE(pow(Number(3), Number(7)) == 2187);
    REQUIRE(pow(Number(-3), Number(7)) == -2187);
    REQUIRE(pow(Number(3), Number(65)) == Number("10301051460877537453973547267843"));
    REQUIRE(pow(Number(1), big) == 1);
    REQUIRE(pow(big, Number(3)) ==
            Number("1881676372353657772546716040589641726257477229849409426207693797722198701224860897069000"));
    REQUIRE_THROWS(pow(big, Number(-3)));
    REQUIRE_THROWS(pow(Number(2), Number(-3)));
    // huge powers have results with more than 2^18 bits (estimated by the bit width of the base times the exponent)
    REQUIRE(!huge_pow(Number(2), Number(131072)));
    REQUIRE(huge_pow(Number(2), Number(131073)));
    REQUIRE(huge_pow(Number(-2), Number(131073)));
    REQUIRE(!huge_pow(big, Number(2702)));
    REQUIRE(huge_pow(big, Number(2703)));
    REQUIRE(huge_pow(Number(2), big));
    REQUIRE(!huge_pow(Number(-1), big));
    REQUIRE(!huge_pow(Number(0), big));
    REQUIRE(!huge_pow(Number(1), big));
    REQUIRE(!huge_pow(big, Number(1)));
    REQUIRE(!huge_pow(Number(2), Number(-3)));
    REQUIRE(!huge_pow(Number(2), -big));
    // absolute value
    REQUIRE(abs(Number(3)) == 3);
    REQUIRE(abs(Number(-3)) == 3);
    REQUIRE(abs(Number(std::numeric_limits<int32_t>::min())) == Number("2147483648"));
    REQUIRE(abs(Number(std::numeric_limits<int32_t>::max())) == 2147483647);
    REQUIRE(abs(-big) == big);
    REQUIRE(abs(big) == big);
    // sign
    REQUIRE(get_sign(Number(3)) == 1);
    REQUIRE(get_sign(Number(0)) == 0);
    REQUIRE(get_sign(Number(-3)) == -1);
    REQUIRE(get_sign(big) == 1);
    REQUIRE(get_sign(-big) == -1);
    // bug
    REQUIRE(Number(2147483647) <= Number("2147483648"));
}

TEST_CASE("number_assign") {
    // big = big must copy the value of the source and leave the source intact
    auto a = Number{"2147483649"};
    auto b = Number{"-9999999999"};
    a = b;
    REQUIRE(a == Number{"-9999999999"});
    REQUIRE(b == Number{"-9999999999"});
    // the same for a big number produced by an overflowing operation
    auto c = Number{std::numeric_limits<int32_t>::min()};
    c /= Number{-1};
    a = c;
    REQUIRE(a == Number{"2147483648"});
    REQUIRE(c == Number{"2147483648"});
    // big = int and int = big; small values always use the small representation
    a = Number{3};
    REQUIRE(a == 3);
    REQUIRE(a.as_int() == 3);
    auto d = Number{3};
    d = b;
    REQUIRE(d == Number{"-9999999999"});
}

TEST_CASE("number_op_assign") {
    // NOTE: in-place operators on big numbers alias input and output
    auto check = [](char const *a, auto op, int32_t b, char const *res) {
        auto x = Number{a};
        op(x, Number{b});
        CAPTURE(a, b, res, x);
        REQUIRE(x == Number{res});
    };
    auto div = [](Number &x, Number const &y) { x /= y; };
    auto mod = [](Number &x, Number const &y) { x %= y; };
    auto mul = [](Number &x, Number const &y) { x *= y; };
    auto add = [](Number &x, Number const &y) { x += y; };
    auto sub = [](Number &x, Number const &y) { x -= y; };
    check("-999999999999", div, -1, "999999999999");
    check("-999999999999", div, 3, "-333333333333");
    check("-1000000000000", div, 3, "-333333333334");
    check("1000000000000", div, -3, "-333333333334");
    check("-1000000000000", div, -3, "333333333333");
    check("-1000000000000", mod, 3, "2");
    check("1000000000000", mod, -3, "-2");
    check("-999999999999", mul, -1, "999999999999");
    check("999999999999", add, 1, "1000000000000");
    check("1000000000000", sub, 1, "999999999999");
}

TEST_CASE("number_bitwise") {
    auto num = [](auto x) { return Number{std::to_string(x)}; };
    // NOLINTNEXTLINE(bugprone-random-generator-seed): the tests should be reproducible
    auto rng = std::mt19937_64{42};

    SECTION("int64") {
        // values at the boundaries of digits and of the int32 representation
        auto values = std::vector<int64_t>{
            0,
            1,
            -1,
            std::numeric_limits<int32_t>::min(),
            std::numeric_limits<int32_t>::max(),
            int64_t{1} << 31,
            -(int64_t{1} << 31) - 1,
            int64_t{1} << 32,
            -(int64_t{1} << 32),
            (int64_t{1} << 32) - 1,
            -(int64_t{1} << 32) + 1,
            std::numeric_limits<int64_t>::min(),
            std::numeric_limits<int64_t>::max(),
        };
        for (int i = 0; i < 200; ++i) {
            auto x = static_cast<int64_t>(rng());
            values.emplace_back(x >> (rng() % 64));
        }
        for (auto a : values) {
            for (auto b : values) {
                REQUIRE((num(a) & num(b)) == num(a & b));
                REQUIRE((num(a) | num(b)) == num(a | b));
                REQUIRE((num(a) ^ num(b)) == num(a ^ b));
            }
        }
    }

    SECTION("big") {
        // the identities are checked against the arithmetic operations
        auto values = std::vector<Number>{};
        for (int i = 0; i < 100; ++i) {
            auto str = std::string{rng() % 2 == 0 ? "-" : ""};
            auto len = 1 + (rng() % 60);
            str.push_back(static_cast<char>('1' + (rng() % 9)));
            for (size_t j = 1; j < len; ++j) {
                str.push_back(static_cast<char>('0' + (rng() % 10)));
            }
            values.emplace_back(str);
        }
        auto pow2 = pow(Number{2}, Number{128});
        values.emplace_back(pow2);
        values.emplace_back(-pow2);
        values.emplace_back(pow2 - Number{1});
        values.emplace_back(-pow2 + Number{1});
        for (auto const &a : values) {
            REQUIRE((a & ~a) == 0);
            REQUIRE((a | ~a) == -1);
            REQUIRE((a ^ a) == 0);
            for (auto const &b : values) {
                REQUIRE((a ^ b) == (a | b) - (a & b));
                REQUIRE(a + b == (a ^ b) + Number{2} * (a & b));
                REQUIRE(~(a & b) == (~a | ~b));
                REQUIRE((a & b) == (b & a));
            }
        }
    }
}

#ifdef __SIZEOF_INT128__

namespace {

// NOTE: __int128 is a compiler extension
__extension__ using int128 = __int128;

auto to_string(int128 x) -> std::string {
    if (x == 0) {
        return "0";
    }
    auto neg = x < 0;
    auto str = std::string{};
    while (x != 0) {
        auto d = static_cast<int>(x % 10);
        str.push_back(static_cast<char>('0' + (d < 0 ? -d : d)));
        x /= 10;
    }
    if (neg) {
        str.push_back('-');
    }
    return {str.rbegin(), str.rend()};
}

auto floor_div(int128 a, int128 b) -> int128 {
    auto q = a / b;
    if (a % b != 0 && ((a < 0) != (b < 0))) {
        --q;
    }
    return q;
}

auto floor_mod(int128 a, int128 b) -> int128 {
    auto r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) {
        r += b;
    }
    return r;
}

//! Numbers with the given value in all available representations.
auto variants(int128 x) -> std::vector<Number> {
    auto str = to_string(x);
    auto res = std::vector<Number>{};
    res.emplace_back(str);
    auto small = x >= std::numeric_limits<int32_t>::min() && x <= std::numeric_limits<int32_t>::max();
    if (small) {
        res.emplace_back(static_cast<int32_t>(x));
        // a big number assigned a small one
        auto big = Number{"99999999999999999999"};
        big = Number{static_cast<int32_t>(x)};
        REQUIRE(big.as_int() == static_cast<int32_t>(x));
        res.emplace_back(std::move(big));
    } else {
        // results of operations overflowing the small representation
        res.emplace_back(Number{str} + Number{0});
        res.emplace_back(-(-Number{str}));
    }
    return res;
}

} // namespace

TEST_CASE("number_pow_big_exponent") {
    // NOTE: only bases -1, 0, and 1 give results of reasonable size
    auto even = Number{"123456789012345678901234567890"};
    auto odd = even + Number{1};
    for (auto base : {-1, 0, 1}) {
        CAPTURE(base);
        auto expected_even = base == 0 ? 0 : 1;
        REQUIRE(pow(Number{base}, even) == expected_even);
        REQUIRE(pow(Number{base}, Number{odd}) == base);
        // the exponent is reused for the result
        auto exp = even;
        auto res = pow(Number{base}, std::move(exp));
        REQUIRE(res == expected_even);
    }
}

TEST_CASE("number_self_assign") {
    auto x = Number{"123456789012345678901234567890"};
    auto const &y = x;
    x = y;
    REQUIRE(x.as_string() == "123456789012345678901234567890");
}

TEST_CASE("number_hash") {
    // NOTE: results of operations can store a single digit in allocated memory
    auto big = Number{"4294967296"};
    auto check = [](Number const &a, Number const &b) {
        REQUIRE(a == b);
        REQUIRE(a.hash() == b.hash());
    };
    check(Number{"2147483648"}, Number{2147483647} + Number{1});
    check(Number{"-2147483649"}, Number{-2147483647 - 1} - Number{1});
    check(Number{"4294967295"}, big - Number{1});
    check(Number{"2147483648"}, Number{"2147483648"} + big - big);
}

TEST_CASE("number_random") {
    // NOLINTNEXTLINE(bugprone-random-generator-seed): the tests should be reproducible
    auto rng = std::mt19937_64{4711};
    auto values = std::vector<int128>{
        0,
        1,
        -1,
        2,
        -2,
        std::numeric_limits<int32_t>::min(),
        std::numeric_limits<int32_t>::max(),
        int128{std::numeric_limits<int32_t>::min()} - 1,
        int128{std::numeric_limits<int32_t>::max()} + 1,
        int128{1} << 32,
        -(int128{1} << 32),
        int128{1} << 62,
        -(int128{1} << 62),
    };
    for (int i = 0; i < 12; ++i) {
        auto x = static_cast<int64_t>(rng() >> 1);
        values.emplace_back(x >> (rng() % 63));
        values.emplace_back(-(x >> (rng() % 63)));
    }

    using Op = std::function<int128(int128, int128)>;
    auto check = [](Number const &x, int128 expected) {
        auto str = to_string(expected);
        CAPTURE(str, x);
        REQUIRE(x == Number{str});
        REQUIRE(compare(x, Number{str}) == 0);
    };

    // binary operators in all forms
    auto test_binary = [&](auto op, auto op_assign, Op const &ref, bool nonzero) {
        for (auto a : values) {
            for (auto b : values) {
                if (nonzero && b == 0) {
                    continue;
                }
                auto expected = ref(a, b);
                for (auto const &x : variants(a)) {
                    for (auto const &y : variants(b)) {
                        CAPTURE(to_string(a), to_string(b));
                        check(op(x, y), expected);
                        check(op(Number{x}, y), expected);
                        check(op(x, Number{y}), expected);
                        check(op(Number{x}, Number{y}), expected);
                        auto z = x;
                        op_assign(z, y);
                        check(z, expected);
                        z = x;
                        op_assign(z, Number{y});
                        check(z, expected);
                        // the operands are unchanged
                        check(x, a);
                        check(y, b);
                    }
                    // aliasing input and output
                    if (!nonzero || a != 0) {
                        auto z = x;
                        op_assign(z, z);
                        check(z, ref(a, a));
                    }
                }
            }
        }
    };
    SECTION("add") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) + std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a += std::forward<decltype(b)>(b); },
                    [](int128 a, int128 b) { return a + b; }, false);
    }
    SECTION("sub") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) - std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a -= std::forward<decltype(b)>(b); },
                    [](int128 a, int128 b) { return a - b; }, false);
    }
    SECTION("mul") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) * std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a *= std::forward<decltype(b)>(b); },
                    [](int128 a, int128 b) { return a * b; }, false);
    }
    SECTION("div") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) / std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a /= std::forward<decltype(b)>(b); }, floor_div, true);
    }
    SECTION("mod") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) % std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a %= std::forward<decltype(b)>(b); }, floor_mod, true);
    }
    SECTION("and") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) & std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a &= std::forward<decltype(b)>(b); },
                    [](int128 a, int128 b) { return a & b; }, false);
    }
    SECTION("or") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) | std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a |= std::forward<decltype(b)>(b); },
                    [](int128 a, int128 b) { return a | b; }, false);
    }
    SECTION("xor") {
        test_binary([](auto &&a, auto &&b) { return std::forward<decltype(a)>(a) ^ std::forward<decltype(b)>(b); },
                    [](Number &a, auto &&b) { a ^= std::forward<decltype(b)>(b); },
                    [](int128 a, int128 b) { return a ^ b; }, false);
    }
    SECTION("unary") {
        for (auto a : values) {
            for (auto const &x : variants(a)) {
                CAPTURE(to_string(a));
                check(-x, -a);
                check(-Number{x}, -a);
                check(~x, ~a);
                check(~Number{x}, ~a);
                check(abs(x), a < 0 ? -a : a);
                check(abs(Number{x}), a < 0 ? -a : a);
                REQUIRE(get_sign(x) == (a > 0) - (a < 0));
                check(x, a);
            }
        }
    }
    SECTION("pow") {
        for (auto a : values) {
            if (a > (int128{1} << 20) || a < -(int128{1} << 20)) {
                continue;
            }
            for (int32_t e = 0; e <= 5; ++e) {
                auto expected = int128{1};
                for (int32_t i = 0; i < e; ++i) {
                    expected *= a;
                }
                for (auto const &x : variants(a)) {
                    CAPTURE(to_string(a), e);
                    check(pow(x, Number{e}), expected);
                    check(pow(Number{x}, Number{e}), expected);
                }
            }
        }
    }
    SECTION("compare and assign") {
        for (auto a : values) {
            for (auto b : values) {
                for (auto const &x : variants(a)) {
                    for (auto const &y : variants(b)) {
                        CAPTURE(to_string(a), to_string(b));
                        REQUIRE((compare(x, y) <=> 0) == (a <=> b));
                        if (auto ib = y.as_int(); ib) {
                            REQUIRE((compare(x, *ib) <=> 0) == (a <=> b));
                            REQUIRE((compare(*ib, x) <=> 0) == (b <=> a));
                        }
                        auto z = x;
                        z = y;
                        check(z, b);
                        check(y, b);
                        z = x;
                        z = Number{y};
                        check(z, b);
                        auto w = Number{x};
                        check(w, a);
                    }
                }
            }
        }
    }
}

#endif

} // namespace CppClingo::Test

// NOLINTEND(readability-magic-numbers)
