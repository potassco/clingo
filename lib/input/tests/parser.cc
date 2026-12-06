#include <clingo/input/parser.hh>

#include "test.hh"

#include <catch2/catch_test_macros.hpp>

namespace CppClingo::Input::Test {

TEST_CASE("parsev2") {
    std::vector<std::pair<MessageCode, std::string>> messages;
    auto store = make_symbol_store(true, false);
    auto log = Logger{[&](MessageCode code, std::string_view str) { messages.emplace_back(code, str); }};
    auto parser = Parser{log, *store};

    SECTION("symbol") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_symbol());
        };
        REQUIRE(parse("1") == "1");
        REQUIRE(parse("0o0") == "0");
        REQUIRE(parse("0o102") == "66");
        REQUIRE(parse("|-1|") == "1");
        REQUIRE(parse("|x|") == "<failed>");
        REQUIRE(parse("a") == "a");
        REQUIRE(parse("a()") == "a");
        REQUIRE(parse("a(1+2)") == "a(3)");
        REQUIRE(parse("a(1+2,3)") == "a(3,3)");
        REQUIRE(parse("a(1+2,3,4)") == "a(3,3,4)");
        REQUIRE(parse("a(1,)") == "<failed>");
        REQUIRE(parse("1-2") == "-1");
        REQUIRE(parse("(,)") == "()");
        REQUIRE(parse("(1,)") == "(1,)");
        REQUIRE(parse("(1,2)") == "(1,2)");
        REQUIRE(parse("(1,2,3)") == "(1,2,3)");
        REQUIRE(parse("(1+2)") == "3");
        REQUIRE(parse(R"("a")") == R"("a")");
        REQUIRE(parse(R"("a\nb")") == R"("a\nb")");
        REQUIRE(parse("1'000") == "1000");
        REQUIRE(parse("12'345'678") == "12345678");
        // operator precedence and associativity
        REQUIRE(parse("1+2*3") == "7");
        REQUIRE(parse("2*3+1") == "7");
        REQUIRE(parse("1-2-3") == "-4");
        REQUIRE(parse("2**3**2") == "512");
        REQUIRE(parse("-2**2") == "-4");
        REQUIRE(parse("7\\2*3") == "3");
        REQUIRE(parse("f(1 2)") == "<failed>");
        REQUIRE(parse("(1 2)") == "<failed>");
        // undefined operations are errors
        auto undefined = [&](char const *str) -> std::string {
            REQUIRE(parse(str) == "<failed>");
            REQUIRE(messages.size() == 1);
            return messages.back().second;
        };
        REQUIRE(undefined("1/0") == "<input>:1:1-4: error: operation undefined:\n  1/0");
        REQUIRE(undefined("2*-a") == "<input>:1:1-5: error: operation undefined:\n  2*(-a)");
        REQUIRE(undefined("-(1,2)") == "<input>:1:1-7: error: operation undefined:\n  -(1,2)");
        REQUIRE(undefined("f(|x|)") == "<input>:1:3-6: error: operation undefined:\n  |x|");
        REQUIRE(undefined("f\"{a:d}\"") == "<input>:1:1-9: error: operation undefined:\n  f\"{a:d}\"");
        // format strings are evaluated
        REQUIRE(parse("f\"{1+2}\"") == "\"3\"");
        REQUIRE(parse("f(f\"a{g(1)}b\")") == "f(\"ag(1)b\")");
        // terms that are not values are rejected
        REQUIRE(undefined("X") == "<input>:1:1-2: error: variables not permitted in this context");
        REQUIRE(undefined("f(1..2)") == "<input>:1:3-7: error: intervals not permitted in this context");
        REQUIRE(undefined("f(1;2)") == "<input>:1:1-7: error: pools not permitted in this context");
        REQUIRE(undefined("@f(1)") == "<input>:1:1-6: error: external functions not permitted in this context");
        REQUIRE(undefined("f\"{X}\"") == "<input>:1:4-5: error: variables not permitted in this context");
    }
    SECTION("const_def") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_const_def());
        };
        REQUIRE(parse("x=5") == "(x, 5)");
        REQUIRE(parse("x=f\"{2*3}\"") == "(x, \"6\")");
        REQUIRE(parse("x==5") == "<failed>");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().second == "<input>:1:2-4: error: expected one of '=' but got '=='");
    }
    SECTION("program_parts") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_program_parts());
        };
        REQUIRE(parse("") == "[]");
        REQUIRE(parse("p") == "[(p, [])]");
        REQUIRE(parse("p(1)") == "[(p, [1])]");
        REQUIRE(parse("p(1),p(2),q(3)") == "[(p, [1]), (p, [2]), (q, [3])]");
        REQUIRE(parse("p(1+2,f\"{1}\")") == "[(p, [3, \"1\"])]");
    }
    SECTION("fold") {
        // functions and tuples whose arguments are symbols are folded into symbols
        auto symbolic = [&](char const *str) -> bool {
            parser.init(str, store->string_ref("<input>"));
            auto term = parser.parse_term();
            REQUIRE(term.has_value());
            return std::holds_alternative<TermSymbol>(*term);
        };
        REQUIRE(symbolic("f(a,1,\"s\")"));
        REQUIRE(symbolic("f(g(a),(1,2))"));
        REQUIRE(symbolic("(1,2)"));
        REQUIRE(symbolic("(1,)"));
        REQUIRE(symbolic("f()"));
        REQUIRE(symbolic("(,)"));
        REQUIRE(symbolic("(a)"));
        REQUIRE(!symbolic("f(X)"));
        REQUIRE(!symbolic("(a,X)"));
        REQUIRE(!symbolic("f(a;b)"));
        REQUIRE(!symbolic("(1,2;3)"));
        REQUIRE(!symbolic("@f(a)"));
    }
    SECTION("term") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_term());
        };
        REQUIRE(parse("(-a+b)") == "-a+b");
        REQUIRE(parse("||a;b|;c|") == "||a;b|;c|");
        REQUIRE(parse("42") == "42");
        REQUIRE(parse("1'000'000'000'000'123") == "1000000000000123");
        REQUIRE(parse("f") == "f");
        REQUIRE(parse("f(  )+5") == "f+5");
        REQUIRE(parse("f(1)") == "f(1)");
        REQUIRE(parse("f ( 1 , 2 ; 4 )") == "f(1,2;4)");
        REQUIRE(parse("1 + f") == "1+f");
        REQUIRE(parse("@f(1,2)") == "@f(1,2)");
        REQUIRE(parse("|42|") == "|42|");
        REQUIRE(parse("||42||") == "||42||");
        REQUIRE(parse("f(_,X)") == "f(_,X)");
        REQUIRE(parse("(a)") == "a");
        REQUIRE(parse("(a;a,b;a,b,c)") == "(a;a,b;a,b,c)");
        REQUIRE(parse("(a, ; a,b,;a,b,c, )") == "(a,;a,b;a,b,c)");
        REQUIRE(parse("(a)") == "a");
        REQUIRE(parse("(a,)") == "(a,)");
        REQUIRE(parse("()") == "()");
        REQUIRE(parse("(;)") == "(;)");
        REQUIRE(parse("(a,;a)") == "(a,;a)");
        REQUIRE(parse("f(;)") == "f(;)");
        REQUIRE(parse("f(\"x\")") == "f(\"x\")");
        REQUIRE(parse("f(\"\\n\")") == "f(\"\\n\")");
        REQUIRE(parse("f(\"\\t\")") == "f(\"\\t\")");
        REQUIRE(parse("f(\"\\r\")") == "f(\"\\r\")");
        REQUIRE(parse("f(\"\\u{041}\")") == "f(\"A\")");
        REQUIRE(parse("f(\"\\u{2665}\")") == "f(\"♥\")");
        REQUIRE(parse("f(\"\\u{1F602}\")") == "f(\"😂\")");
        REQUIRE(parse("f(\"\\u{FF}\")") == "f(\"\xC3\xBF\")");
        REQUIRE(parse("f(\"\\u{1F600}\")") == "f(\"\xF0\x9F\x98\x80\")");
        REQUIRE(parse("f(\"\\u{10FFFF}\")") == "f(\"\xF4\x8F\xBF\xBF\")");
        REQUIRE(parse("f(\"hello\\u{00E9}\\nworld\")") == "f(\"helloé\\nworld\")");
        REQUIRE(parse("f\"hello\\nworld\"") == "f\"hello\\nworld\"");
        REQUIRE(parse("f\"hello\\tworld\"") == "f\"hello\\tworld\"");
        REQUIRE(parse("f\"hello\\rworld\"") == "f\"hello\\rworld\"");
        REQUIRE(parse("f\"{{hello}}\"") == "f\"{{hello}}\"");
        REQUIRE(parse("f\"hello\\u{00E9}\\nworld\"") == "f\"helloé\\nworld\"");
        REQUIRE(parse("a+b+c") == "a+b+c");
        REQUIRE(parse("a*b+c") == "a*b+c");
        REQUIRE(parse("a+b*c") == "a+b*c");
        REQUIRE(parse("a**b**c") == "a**b**c");
        REQUIRE(parse("a+(-b)") == "a+(-b)");
        REQUIRE(parse("-a+b") == "-a+b");
        REQUIRE(parse("-a**b") == "-a**b");
        REQUIRE(parse("(-a)**b") == "(-a)**b");
        REQUIRE(parse("-f(1+2)") == "-f(1+2)");
        REQUIRE(parse("-f(1+X)") == "-f(1+X)");
        REQUIRE(parse("f\"{X}\"") == "f\"{X}\"");
        REQUIRE(parse("f\"{X[0].name}\"") == "f\"{X[0].name}\"");
        REQUIRE(parse("f\"{X!r}\"") == "f\"{X!r}\"");
        REQUIRE(parse("f\"{X:<}\"") == "f\"{X:<}\"");
        REQUIRE(parse("f\"{X: <}\"") == "f\"{X: <}\"");
        REQUIRE(parse("f\"{X:+}\"") == "f\"{X:+}\"");
        REQUIRE(parse("f\"{X:#}\"") == "f\"{X:#}\"");
        REQUIRE(parse("f\"{X:13}\"") == "f\"{X:13}\"");
        REQUIRE(parse("f\"{X:,}\"") == "f\"{X:,}\"");
        REQUIRE(parse("f\"{X:x}\"") == "f\"{X:x}\"");
        REQUIRE(parse("f\"{X[0]!r: <+#13_x}\"") == "f\"{X[0]!r: <+#13_x}\"");
        REQUIRE(parse("f\"{X:05}\"") == "f\"{X:05}\"");
        REQUIRE(parse("f\"{X:0}\"") == "f\"{X:0}\"");
        REQUIRE(parse("f\"{X:<007,}\"") == "f\"{X:<07,}\"");
        REQUIRE(parse("f\"{X:,x}\"") == "<failed>");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().second == "<input>:1:5-8: error: invalid format specification `:,x`");
        REQUIRE(parse("f\"{X:_c}\"") == "<failed>");
        REQUIRE(parse("f\"{X:,n}\"") == "<failed>");

        REQUIRE(parse(R"(f((), (a), (@a,), (,), (,;), (;;a,;,;;), "a", _, X * 2 + 1, -1+2*3, g(;f,x;;g;)))") ==
                R"(f((),a,(@a,),(),(;),(;;a,;;;),"a",_,X*2+1,-1+2*3,g(;f,x;;g;)))");

        REQUIRE(parse("f(x,)") == "<failed>");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().first == MessageCode::error);
        REQUIRE(messages.back().second == "<input>:1:5-6: error: expected one of <term> but got ')'");
        REQUIRE(parse("(*)") == "<failed>");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().first == MessageCode::error);
        REQUIRE(messages.back().second == "<input>:1:3-4: error: expected one of ',' but got ')'");
    }
    SECTION("theory_term") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_theory_term());
        };
        REQUIRE(parse("1") == "1");
        REQUIRE(parse("X") == "X");
        REQUIRE(parse("_") == "_");
        REQUIRE(parse(R"("x")") == R"("x")");
        REQUIRE(parse("not 1") == "not 1");
        REQUIRE(parse("1+1") == "1 + 1");
        REQUIRE(parse("- + 1 + * 1 - 3") == "- + 1 + * 1 - 3");
        REQUIRE(parse("+- *a -* + c") == "+- * a -* + c");
        REQUIRE(parse("f()") == "f");
        REQUIRE(parse("f(1)") == "f(1)");
        REQUIRE(parse("f(1,2)") == "f(1,2)");
        REQUIRE(parse("f(1,2,3)") == "f(1,2,3)");

        REQUIRE(parse("()") == "()");
        REQUIRE(parse("(,)") == "()");
        REQUIRE(parse("(1)") == "1");
        REQUIRE(parse("(1,)") == "(1,)");
        REQUIRE(parse("(1,2)") == "(1,2)");
        REQUIRE(parse("(1,2,)") == "(1,2)");
        REQUIRE(parse("(1,2,3)") == "(1,2,3)");
        REQUIRE(parse("(1,2,3,)") == "(1,2,3)");

        REQUIRE(parse("f((),(1),(1,),[],[1],[1,2],{},{1},{1,2})") == "f((),1,(1,),[],[1],[1,2],{},{1},{1,2})");
    }
    SECTION("literal") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_literal());
        };
        REQUIRE(parse("#true") == "#true");
        REQUIRE(parse("#false") == "#false");
        REQUIRE(parse("1 < 2") == "1<2");
        REQUIRE(parse("1 < 2<=3") == "1<2<=3");
        REQUIRE(parse("-f+1 < 2") == "-f+1<2");
        REQUIRE(parse("p(X)") == "p(X)");
        REQUIRE(parse("-p(X)") == "-p(X)");
        REQUIRE(parse("not p") == "not p");
        REQUIRE(parse("not not p") == "not not p");
        REQUIRE(parse("5") == "<failed>");
        REQUIRE(parse("~p") == "<failed>");
        REQUIRE(parse("@f(1)") == "<failed>");
        REQUIRE(parse("-@f(1)") == "<failed>");

        REQUIRE(parse("p(1;2,*;*;*,*)") == "p(1;2,*;*;*,*)");
        REQUIRE(parse("p(*)") == "p(*)");
        REQUIRE(parse("p(*,1)") == "p(*,1)");
        REQUIRE(parse("p((*,))") == "p((*,))");
        REQUIRE(parse("p((1;2,*;*,;*,*))") == "p((1;2,*;*,;*,*))");
    }
    SECTION("body_literal") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_body_literal());
        };
        // negation
        REQUIRE(parse("a") == "a");
        REQUIRE(parse("not a") == "not a");
        REQUIRE(parse("not not a") == "not not a");
        REQUIRE(parse("#true") == "#true");
        REQUIRE(parse("#false") == "#false");
        // theory_atom | aggregate | set_aggregate
        REQUIRE(parse("&x{}") == "&x");
        REQUIRE(parse("not &x{}") == "not &x");
        REQUIRE(parse("#count{}") == "#count { }");
        REQUIRE(parse("{}") == "{ }");
        // atom_like relation aggregate
        REQUIRE(parse("a<{}") == "a < { }");
        REQUIRE(parse("a<#count{}") == "a < #count { }");
        // atom_like relation term ...
        REQUIRE(parse("a<b<c") == "a<b<c");
        REQUIRE(parse("a<a:a") == "a<a: a");
        // atom_like aggregate
        REQUIRE(parse("a{}") == "a <= { }");
        REQUIRE(parse("a#count{}") == "a <= #count { }");
        // term aggregate
        REQUIRE(parse("a+1{}") == "a+1 <= { }");
        REQUIRE(parse("a+1#count{}") == "a+1 <= #count { }");
        // term relation aggregate
        REQUIRE(parse("a+1<{}") == "a+1 < { }");
        REQUIRE(parse("a+1<#count{}") == "a+1 < #count { }");
        // term relation term ...
        REQUIRE(parse("a+1<b<c") == "a+1<b<c");
        REQUIRE(parse("a+1<a:a") == "a+1<a: a");
        // atom ...
        REQUIRE(parse("-a") == "-a");
        REQUIRE(parse("-a(X)") == "-a(X)");
        REQUIRE(parse("a:b,c") == "a: b, c");
        REQUIRE(parse("#true:a") == "#true: a");
        REQUIRE(parse("not #true:a") == "not #true: a");
        // aggregates with guards
        REQUIRE(parse("a<{}<b") == "a < { } < b");
        REQUIRE(parse("a{}b") == "a <= { } <= b");
        REQUIRE(parse("X = #sort { }") == "X = #sort { }");
        // aggregate elements
        REQUIRE(parse("#sum{:a;1:a;1,2:a,b,c}") == "#sum { : a; 1: a; 1,2: a, b, c }");
        REQUIRE(parse("{1<2;1<2:a;a:b;a:b,c}") == "{ 1<2; 1<2: a; a: b; a: b, c }");
        // sort literals
        REQUIRE(parse("(X,Y)=#sort{Z:p(Z)}") == "(X,Y) = #sort { Z: p(Z) }");
        REQUIRE(parse("(X,Y)=#sort{(A,B):p(A,B)}") == "(X,Y) = #sort { (A,B): p(A,B) }");
    }

    SECTION("head_literal") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_head_literal());
        };
        // theory_atom | aggregate | set_aggregate | not disjunction
        REQUIRE(parse("&x{}") == "&x");
        REQUIRE(parse("#count{}") == "#count { }");
        REQUIRE(parse("{}") == "{ }");
        REQUIRE(parse("not a") == "not a");
        // atom_like relation aggregate
        REQUIRE(parse("a<{}") == "a < { }");
        REQUIRE(parse("a<#count{}") == "a < #count { }");
        // atom_like relation term ...
        REQUIRE(parse("a<b<c") == "a<b<c");
        REQUIRE(parse("a<a:a") == "a<a: a");
        REQUIRE(parse("a<a:a;a") == "a<a: a; a");
        REQUIRE(parse("a<a,a") == "a<a; a");
        // atom_like aggregate
        REQUIRE(parse("a{}") == "a <= { }");
        REQUIRE(parse("a#count{}") == "a <= #count { }");
        // term aggregate
        REQUIRE(parse("a+1 { }") == "a+1 <= { }");
        REQUIRE(parse("a+1#count{}") == "a+1 <= #count { }");
        // term relation aggregate
        REQUIRE(parse("a+1<{}") == "a+1 < { }");
        REQUIRE(parse("a+1<#count{}") == "a+1 < #count { }");
        // term relation term ...
        REQUIRE(parse("a+1<b<c") == "a+1<b<c");
        REQUIRE(parse("a+1<a:a") == "a+1<a: a");
        REQUIRE(parse("a+1<a:a;a") == "a+1<a: a; a");
        REQUIRE(parse("a+1<a,a") == "a+1<a; a");
        REQUIRE(parse("a+1<>a,a") == "a+1!=a; a");
        REQUIRE(parse("a+1><a,a") == "<failed>");
        // atom ...
        REQUIRE(parse("-a") == "-a");
        REQUIRE(parse("-a(X)") == "-a(X)");
        REQUIRE(parse("a:a") == "a: a");
        REQUIRE(parse("a:a;a") == "a: a; a");
        REQUIRE(parse("a,b") == "a; b");
        REQUIRE(parse("a;b") == "a; b");
        REQUIRE(parse("a|b") == "a; b");
        REQUIRE(parse("#true|#false|not #true") == "#true; #false; not #true");
        // aggregates with guards
        REQUIRE(parse("a<{}<b") == "a < { } < b");
        REQUIRE(parse("a{}b") == "a <= { } <= b");
        // aggregate elements
        REQUIRE(parse("#sum{: a; 1: a; 1,2: a: b, c}") == "#sum { : a; 1: a; 1,2: a: b, c }");
        REQUIRE(parse("{1<2;1<2:a;a:b;a:b,c}") == "{ 1<2; 1<2: a; a: b; a: b, c }");
        // theory atoms
        REQUIRE(parse("&p(X){43+-Y:a} <== 7") == "&p(X) { 43 +- Y: a } <== 7");
    }

    SECTION("parse_theory") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            auto a = to_str(parser.parse_body_literal());
            parser.init(str, store->string_ref("<input>"));
            auto b = to_str(parser.parse_head_literal());
            REQUIRE(a == b);
            return a;
        };
        // empty guards/elements
        REQUIRE(parse("&p(x,y;z){}<=a") == "&p(x,y;z) { } <= a");
        REQUIRE(parse("&p(x,y;z)<=a") == "&p(x,y;z) { } <= a");
        REQUIRE(parse("&p(x,y;z){}") == "&p(x,y;z)");
        REQUIRE(parse("&p(x,y;z)") == "&p(x,y;z)");
        // empty tuples/conditions
        REQUIRE(parse("&p{1:a}") == "&p { 1: a }");
        REQUIRE(parse("&p{1}") == "&p { 1 }");
        REQUIRE(parse("&p{1:}") == "&p { 1 }");
        REQUIRE(parse("&p{:a}") == "&p { : a }");
        REQUIRE(parse("&p{:}") == "&p { :  }");
        // term types
        REQUIRE(parse("&p{1}") == "&p { 1 }");
        REQUIRE(parse("&p{a}") == "&p { a }");
        REQUIRE(parse("&p{\"a\"}") == "&p { \"a\" }");
        REQUIRE(parse("&p{#sup}") == "&p { #sup }");
        REQUIRE(parse("&p{_X}") == "&p { _X }");
        REQUIRE(parse("&p{_}") == "&p { _ }");
        // tuple
        REQUIRE(parse("&p{()}") == "&p { () }");
        REQUIRE(parse("&p{(a)}") == "&p { a }");
        REQUIRE(parse("&p{(a,b)}") == "&p { (a,b) }");
        REQUIRE(parse("&p{(a,b,)}") == "&p { (a,b) }");
        REQUIRE(parse("&p{(a,)}") == "&p { (a,) }");
        // set
        REQUIRE(parse("&p{{}}") == "&p { {} }");
        REQUIRE(parse("&p{{a}}") == "&p { {a} }");
        REQUIRE(parse("&p{{a,b}}") == "&p { {a,b} }");
        // list
        REQUIRE(parse("&p{[]}") == "&p { [] }");
        REQUIRE(parse("&p{[a]}") == "&p { [a] }");
        REQUIRE(parse("&p{[a,b]}") == "&p { [a,b] }");
        // unparsed
        REQUIRE(parse("&p{+- *a -* + c}") == "&p { +- * a -* + c }");
    }
    SECTION("statement") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_statement());
        };
        // rule
        REQUIRE(parse("a.") == "a.");
        REQUIRE(parse("a:-.") == "a.");
        REQUIRE(parse("a:-b.") == "a :- b.");
        REQUIRE(parse("a:-b,c.") == "a :- b; c.");
        REQUIRE(parse("a:-b;c.") == "a :- b; c.");
        REQUIRE(parse("a:-a:b,c;d.") == "a :- a: b, c; d.");
        REQUIRE(parse(":-.") == " :- .");
        // a bar directly after a colon starts an absolute value (like in clingo 5)
        REQUIRE(parse("a : |X| > 1 :- b(X).") == "a: |X|>1 :- b(X).");
        REQUIRE(parse("a : b | c.") == "a: b; c.");
        REQUIRE(parse("a : ; c.") == "a: ; c.");
        // empty aggregate elements keep their colon
        REQUIRE(parse(":- #count{ a; : }.") == " :- #count { a; : }.");
        // format strings can start literals
        REQUIRE(parse(R"(:- f"{X}" = Y.)") == R"( :- f"{X}"=Y.)");
        // atoms must not be parenthesized (like in clingo 5)
        REQUIRE(parse("(g).") == "<failed>");
        REQUIRE(parse("-(g).") == "<failed>");
        REQUIRE(parse("a :- ((g)).") == "<failed>");
        REQUIRE(parse("(p(X)) :- q(X).") == "<failed>");
        REQUIRE(parse("f((g)) :- (g) < 1.") == "f(g) :- g<1.");
        // projections in tuples
        REQUIRE(parse("a :- p((*,1)).") == "a :- p((*,1)).");
        REQUIRE(parse("a :- p((*,*;1,*)).") == "a :- p((*,*;1,*)).");
        // signed Boolean literals in heads
        REQUIRE(parse("not #true.") == " :- .");
        REQUIRE(parse("not not #true :- a.") == "not not #true :- a.");

        // parts
        REQUIRE(parse("#parts .") == "#parts . [default]");
        REQUIRE(parse("#parts p(1), q. [override]") == "#parts p(1),q. [override]");

        // optimize
        REQUIRE(parse(":~ . [1]") == " :~ . [1]");
        REQUIRE(parse(":~ . [1@2]") == " :~ . [1@2]");
        REQUIRE(parse(":~ a. [1]") == " :~ a. [1]");
        REQUIRE(parse(":~ a; b. [1]") == " :~ a; b. [1]");
        REQUIRE(parse("#minimize {}.") == "#minimize { }.");
        REQUIRE(parse("#maximize {}.") == "#maximize { }.");
        REQUIRE(parse("#minimize {1}.") == "#minimize { 1 }.");
        REQUIRE(parse("#minimize {1@2}.") == "#minimize { 1@2 }.");
        REQUIRE(parse("#minimize {1@2,3,4}.") == "#minimize { 1@2,3,4 }.");
        REQUIRE(parse("#minimize {1@2,3,4:a}.") == "#minimize { 1@2,3,4: a }.");
        REQUIRE(parse("#minimize {1@2;3@4}.") == "#minimize { 1@2; 3@4 }.");

        // show
        REQUIRE(parse("#show a/2.") == "#show a/2.");
        REQUIRE(parse("#show -a/2.") == "#show -a/2.");
        REQUIRE(parse("#show -a/2. [true]") == "#show -a/2.");
        REQUIRE(parse("#show -a/2. [false]") == "#show -a/2. [false]");
        // Note: the print function could be refined to omit the parenthesis
        REQUIRE(parse("#show a()/2.") == "#show (a/2): .");
        REQUIRE(parse("#show (a)/2.") == "#show (a/2): .");
        REQUIRE(parse("#show -a()/2.") == "#show (-a/2): .");
        REQUIRE(parse("#show (-a/2).") == "#show (-a/2): .");
        REQUIRE(parse("#show (-a()/2).") == "#show (-a/2): .");
        // parentheses that are not printed do not hide signatures
        REQUIRE(parse("#show -(a)/2.") == "#show (-a/2): .");
        REQUIRE(parse("#show a/(2).") == "#show (a/2): .");
        REQUIRE(parse("#show ((a/2)).") == "#show (a/2): .");
        REQUIRE(parse("#show (a/2): .") == "#show (a/2): .");
        REQUIRE(parse("#show p(X).") == "#show p(X): .");
        REQUIRE(parse("#show p(X): .") == "#show p(X): .");
        REQUIRE(parse("#show p(X): a.") == "#show p(X): a.");

        // defined
        REQUIRE(parse("#defined a/2.") == "#defined a/2.");
        REQUIRE(parse("#defined -a/2.") == "#defined -a/2.");

        // project
        REQUIRE(parse("#project a/2.") == "#project a/2.");
        REQUIRE(parse("#project -a/2.") == "#project -a/2.");
        REQUIRE(parse("#project p(X).") == "#project p(X).");
        REQUIRE(parse("#project p(X): .") == "#project p(X).");
        REQUIRE(parse("#project p(X): a.") == "#project p(X): a.");
        REQUIRE(parse("#project a.") == "#project a.");
        REQUIRE(parse("#project -a.") == "#project -a.");
        REQUIRE(parse("#project a: b.") == "#project a: b.");
        REQUIRE(parse("#project -a: b.") == "#project -a: b.");
        REQUIRE(parse("#project -p(X): a(X).") == "#project -p(X): a(X).");

        // edge
        REQUIRE(parse("#edge (a,b).") == "#edge (a,b).");
        REQUIRE(parse("#edge (a,b):.") == "#edge (a,b).");
        REQUIRE(parse("#edge (a,b): c.") == "#edge (a,b): c.");
        REQUIRE(parse("#edge (a,b;c,d): e.") == "#edge (a,b;c,d): e.");
        REQUIRE(parse("#edge (a,b;c,d): e; f.") == "#edge (a,b;c,d): e; f.");

        // heuristic
        REQUIRE(parse("#heuristic a. [level@1,true]") == "#heuristic a. [level@1,true]");
        REQUIRE(parse("#heuristic a. [level,true]") == "#heuristic a. [level,true]");
        REQUIRE(parse("#heuristic a:. [level,true]") == "#heuristic a. [level,true]");
        REQUIRE(parse("#heuristic -a. [level,true]") == "#heuristic -a. [level,true]");
        REQUIRE(parse("#heuristic a:a; b. [level,true]") == "#heuristic a: a; b. [level,true]");

        // script
        REQUIRE(parse("#script   ( python  )     code   #end.") == "#script (python)     code   #end.");
        REQUIRE(parse("#script (python)\ncode\n#end.") == "#script (python)\ncode\n#end.");
        REQUIRE(parse("#script (python) всем привет #end.") == "#script (python) всем привет #end.");

        // external
        REQUIRE(parse("#external a(X): b(X).") == "#external a(X): b(X).");
        REQUIRE(parse("#external -a(X): b(X).") == "#external -a(X): b(X).");
        REQUIRE(parse("#external a(X): b(X). [X]") == "#external a(X): b(X). [X]");

        // include
        REQUIRE(parse("#include \"abc\".") == "#include \"abc\".");
        REQUIRE(parse("#include <abc>.") == "#include <abc>.");

        // program
        REQUIRE(parse("#program base.") == "#program base.");
        REQUIRE(parse("#program base().") == "#program base.");
        REQUIRE(parse("#program step(t).") == "#program step(t).");
        REQUIRE(parse("#program step(k,t).") == "#program step(k,t).");

        // const
        REQUIRE(parse("#const x=42.") == "#const x=42. [default]");
        REQUIRE(parse("#const x=42. [default]") == "#const x=42. [default]");
        REQUIRE(parse("#const x=42. [override]") == "#const x=42. [override]");

        char const *theory = R"(#theory y {
  a { };
  b { - : 10, unary };
  b {
    - : 10, unary;
    + : 9, binary, right
  };
  &p/0: a, {+,-}, b, head
}.)";

        // theory
        REQUIRE(parse("#theory x {}.") == "#theory x { }.");
        REQUIRE(parse(theory) == theory);
        // the token after a term definition is lexed in normal mode
        REQUIRE(parse("#theory t { a { };&p/0: a, any }.") == "#theory t {\n  a { };\n  &p/0: a, any\n}.");
        // operators may end with a colon
        REQUIRE(parse("#theory t { s { -: : 0, unary } }.") == "#theory t {\n  s { -: : 0, unary }\n}.");
        // the token after an operator definition is lexed in normal mode
        REQUIRE(parse("#theory t { a { + : 0, unary;- : 0, binary, left;* : 1, binary, right } }.") ==
                "#theory t {\n  a {\n    + : 0, unary;\n    - : 0, binary, left;\n    * : 1, binary, right\n  }\n}.");
        // term and atom definitions can be given in any order
        REQUIRE(parse("#theory t { &p/0: a, any; a { }; &q/0: a, any }.") ==
                "#theory t {\n  a { };\n  &p/0: a, any;\n  &q/0: a, any\n}.");
        // the keyword not can be a theory operator
        REQUIRE(parse("#theory t { a { not : 0, unary; not : 1, binary, left }; &p/0: a, {not}, a, any }.") ==
                "#theory t {\n  a {\n    not : 0, unary;\n    not : 1, binary, left\n  };\n  &p/0: a, {not}, a, any\n}.");
        REQUIRE(parse("&p { not 1; 1 not 2 } not 3.") == "&p { not 1; 1 not 2 } not 3.");

        // extra
        REQUIRE(parse("X=Y+Z=Z: cond.") == "X=Y+Z=Z: cond.");
        REQUIRE(parse("x :- not X=Y+Z=Z: cond.") == "x :- not X=Y+Z=Z: cond.");
        REQUIRE(parse("h :- X=Y, not q(Y), p(X).") == "h :- X=Y; not q(Y); p(X).");
        REQUIRE(parse("h :- X>=1; X<=5, X>=3, X<=7.") == "h :- X>=1; X<=5; X>=3; X<=7.");
        REQUIRE(parse("h :- a, 1<=X<=Y, b.") == "h :- a; 1<=X<=Y; b.");
        REQUIRE(parse("h :- 1==X==Y.") == "h :- 1=X=Y.");
        REQUIRE(parse("h(X) :- X==#count{a}.") == "h(X) :- X = #count { a }.");
        REQUIRE(parse("&count { X: X+Y=6, -3*X+Y=2 } >= 1 :- X>=0.") == "&count { X: X+Y=6, -3*X+Y=2 } >= 1 :- X>=0.");
    }

    SECTION("scan_recover") {
        std::istringstream in{"a. . b(. c."};
        parser.init(in, store->string_ref("<input>"));
        REQUIRE(to_str(parser.scan()) == "(a., T)");
        REQUIRE(to_str(parser.scan()) == "(c., F)");
    }

    SECTION("scan_comments") {
        std::istringstream in{"%p\na.%a\nb%b\n.%c\nc%d\n"};
        parser.init(in, store->string_ref("<input>"));
        REQUIRE(to_str(parser.scan()) == "(%p, T)");
        REQUIRE(to_str(parser.scan()) == "(a., T)");
        REQUIRE(to_str(parser.scan()) == "(%a, T)");
        REQUIRE(to_str(parser.scan()) == "(%b, T)");
        REQUIRE(to_str(parser.scan()) == "(b., T)");
        REQUIRE(to_str(parser.scan()) == "(%c, F)");
        REQUIRE(to_str(parser.scan()) == "(%d, T)");
        REQUIRE(to_str(parser.scan()) == "(<failed>, T)");
    }

    SECTION("scan_comments") {
        std::istringstream in{"%xxx"};
        parser.init(in, store->string_ref("<input>"));
        REQUIRE(to_str(parser.scan()) == "(%xxx, T)");
        REQUIRE(to_str(parser.scan()) == "(<failed>, T)");
    }

    SECTION("scan_comments") {
        std::istringstream in{"%"};
        parser.init(in, store->string_ref("<input>"));
        REQUIRE(to_str(parser.scan()) == "(%, T)");
        REQUIRE(to_str(parser.scan()) == "(<failed>, T)");
    }

    SECTION("scan_comment_order") {
        // comments before a statement are reported before it and comments
        // after it after it
        for (auto const *stm : {
                 ":- b.",
                 "a :- b.",
                 "a.",
                 "#show a : b.",
                 "#show a.",
                 "#show a/0.",
                 ":~ b. [1]",
                 "#minimize { 1 }.",
                 "#external a.",
                 "#external a. [true]",
                 "#heuristic a. [1,true]",
                 "#project a.",
                 "#project a/0.",
                 "#defined a/0.",
                 "#edge (a,b).",
                 "#const a = 1.",
                 "#program a.",
                 "#include \"x\".",
                 "#show.",
                 "#theory x { }.",
                 "&a { }.",
             }) {
            std::istringstream in{std::string{"%a\n"} + stm + " %b\n"};
            parser.init(in, store->string_ref("<input>"));
            auto first = to_str(parser.scan());
            auto second = to_str(parser.scan());
            auto third = to_str(parser.scan());
            INFO(stm);
            CHECK(first == "(%a, T)");
            CHECK(third == "(%b, T)");
            CHECK(second != "(<failed>, T)");
        }
    }

    SECTION("scan_stream_buffer") {
        // inputs exceeding the lexer buffer are refilled and tokens longer than
        // the buffer grow it; the result must match parsing from a string
        auto prg = std::string{};
        for (int i = 0; i < 3000; ++i) {
            prg += "p(" + std::to_string(i) + ",\"" + std::string(i % 37, 'x') + "\").\n";
            if (i % 700 == 0) {
                prg += "%*" + std::string(9000, 'c') + "\n*%\n";
                prg += "q(\"" + std::string(20000, 'y') + "\", f\"{X}" + std::string(5000, 'z') + "\") :- r(X).\n";
            }
        }
        auto scan_all = [&] {
            auto res = std::vector<std::string>{};
            while (true) {
                auto [stm, ok] = parser.scan();
                REQUIRE(ok);
                if (!stm) {
                    break;
                }
                auto out = std::ostringstream{};
                out << std::visit([](auto const &x) { return x.loc(); }, *stm) << ": " << *stm;
                res.emplace_back(out.str());
            }
            return res;
        };
        parser.init(prg, store->string_ref("<input>"));
        auto expected = scan_all();
        std::istringstream in{prg};
        parser.init(in, store->string_ref("<input>"));
        auto stms = scan_all();
        REQUIRE(expected.size() == 3000 + (2 * 5));
        REQUIRE(stms == expected);
    }

    SECTION("scan_recover") {
        // after an error, parsing continues with the next statement; errors in
        // tuples after the dot of a statement end at the closing bracket
        auto scan = [&](char const *str) {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            auto stms = std::vector<std::string>{};
            while (auto stm = parser.scan().first) {
                stms.emplace_back(to_str(*stm));
            }
            auto locs = std::vector<std::string>{};
            for (auto const &[code, msg] : messages) {
                locs.emplace_back(msg.substr(0, msg.find(": error")));
            }
            return std::pair{stms, locs};
        };
        using V = std::vector<std::string>;
        REQUIRE(scan(":~ b. [1 2]\nc d.\ne.") == std::pair{V{"e."}, V{"<input>:1:10-11", "<input>:2:3-4"}});
        REQUIRE(scan("#const a = 1. [x]\nc d.\ne.") == std::pair{V{"e."}, V{"<input>:1:16-17", "<input>:2:3-4"}});
        REQUIRE(scan(":~ b.\nc.\nd e.\nf.") == std::pair{V{"f."}, V{"<input>:2:1-2", "<input>:3:3-4"}});
        REQUIRE(scan("a b.\n. . c.\nd.") == std::pair{V{"c.", "d."}, V{"<input>:1:3-4"}});
    }

    SECTION("scan_block_comments") {
        std::istringstream in{"a. %* % *%\n *% b. %* %* *%"};
        parser.init(in, store->string_ref("<input>"));
        REQUIRE(to_str(parser.scan()) == "(a., T)");
        REQUIRE(to_str(parser.scan()) == "(%* % *%\n *%, T)");
        REQUIRE(to_str(parser.scan()) == "(b., T)");
        REQUIRE(to_str(parser.scan()) == "(<failed>, F)");
    }

    SECTION("scan_unclosed_block_comment") {
        // the location of tokens spanning several lines ends on the last line
        std::istringstream in{"a. %* x\nyz"};
        parser.init(in, store->string_ref("<input>"));
        REQUIRE(to_str(parser.scan()) == "(a., T)");
        messages.clear();
        REQUIRE(to_str(parser.scan()) == "(<failed>, F)");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().second == "<input>:1:4-2:4: error: unterminated block comment");
    }

    SECTION("lexer_errors") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            parser.parse_term();
            REQUIRE(messages.size() == 1);
            return messages.back().second;
        };
        REQUIRE(parse(R"(f("a\x"))") == "<input>:1:3-4: error: unterminated string or invalid escape sequence");
        REQUIRE(parse(R"(f("a)") == "<input>:1:3-4: error: unterminated string or invalid escape sequence");
        REQUIRE(parse("f(#foo)") == "<input>:1:3-7: error: unknown directive `#foo`");
        REQUIRE(parse("f($)") == "<input>:1:3-4: error: unexpected `$`");
        REQUIRE(parse(R"(f"a\q{X}")") == "<input>:1:3-4: error: invalid format string");
        REQUIRE(parse(R"(f"{X:q}")") == "<input>:1:5-6: error: invalid format specification");
        {
            log.reset();
            messages.clear();
            parser.init(std::string_view{"f(\0)", 4}, store->string_ref("<input>"));
            parser.parse_term();
            REQUIRE(messages.size() == 1);
            REQUIRE(messages.back().second == "<input>:1:3-4: error: unexpected null byte");
        }
    }

    SECTION("statement_errors") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            parser.parse_statement();
            REQUIRE(messages.size() == 1);
            return messages.back().second;
        };
        REQUIRE(parse(":~ b. [1 2]") == "<input>:1:10-11: error: expected one of ']' but got <number>");
        REQUIRE(parse("#edge (a b).") == "<input>:1:10-11: error: expected one of ',' but got <identifier>");
        REQUIRE(parse("#const a = 1. [x]") ==
                "<input>:1:16-17: error: expected one of 'default' 'override' but got <identifier>");
        REQUIRE(parse("#program p(a.") == "<input>:1:13-14: error: expected one of ',' ')' but got '.'");
        REQUIRE(parse("a : | b.") == "<input>:1:8-9: error: expected one of '|' ';' but got '.'");
        REQUIRE(parse("a :- b c.") == "<input>:1:8-9: error: expected one of ',' ';' '.' but got <identifier>");
        REQUIRE(parse("#show a/1. [x]") ==
                "<input>:1:13-14: error: expected one of 'true' 'false' but got <identifier>");
        // theory definitions
        REQUIRE(parse("#theory t { ) }.") == "<input>:1:13-14: error: expected one of <identifier> '&' but got ')'");
        // == is only a relation
        REQUIRE(parse("#const x==6.") == "<input>:1:9-11: error: expected one of '=' but got '=='");
        REQUIRE(parse(":- X==#sort{a}.") == "<input>:1:7-12: error: expected one of <term> but got #sort");
        REQUIRE(parse("#theory t { ; }.") == "<input>:1:13-14: error: expected one of <identifier> '&' but got ';'");
        REQUIRE(parse("#theory t { ; &p/0: a, any }.") ==
                "<input>:1:13-14: error: expected one of <identifier> '&' but got ';'");
        REQUIRE(parse("#theory t { a { }; }.") ==
                "<input>:1:20-21: error: expected one of <identifier> '&' but got '}'");
        REQUIRE(parse("#theory t { a { };; &p/0: a, any }.") ==
                "<input>:1:19-20: error: expected one of <identifier> '&' but got ';'");
        REQUIRE(parse("#theory t { &p/0: a, any; }.") ==
                "<input>:1:27-28: error: expected one of <identifier> '&' but got '}'");
        REQUIRE(parse("#theory t { a { } &p/0: a, any }.") ==
                "<input>:1:19-20: error: expected one of ';' '}' but got '&'");
        REQUIRE(parse("#theory t { s { }; q }.") == "<input>:1:22-23: error: expected one of '{' but got '}'");
        // the keyword not is no name of a theory, term definition, or atom definition
        REQUIRE(parse("#theory not { }.") == "<input>:1:9-12: error: expected one of <identifier> but got not");
        REQUIRE(parse("#theory t { not { } }.") ==
                "<input>:1:13-16: error: expected one of <identifier> '&' but got not");
        REQUIRE(parse("#theory t { a { }; &not/0: a, any }.") ==
                "<input>:1:21-24: error: expected one of <identifier> but got not");
        REQUIRE(parse("#theory t { a { }; &p/0: not, any }.") ==
                "<input>:1:26-29: error: expected one of <identifier> but got not");
        // operators glued to the colon of their definition are hinted at
        REQUIRE(parse("#theory t { s { +: 0, unary } }.") ==
                "<input>:1:20-21: error: expected one of ':' but got <number> (missing space in `+ :`?)");
        REQUIRE(parse("#theory t { s { :: 0, unary } }.") ==
                "<input>:1:20-21: error: expected one of ':' but got <number>");
        // errors in theory atoms do not cascade
        REQUIRE(parse("&a { [x y] }.") == "<input>:1:9-10: error: expected one of ',' ']' but got <identifier>");
        REQUIRE(parse("&a { {x y} }.") == "<input>:1:9-10: error: expected one of ',' '}' but got <identifier>");
        REQUIRE(parse("&a { x y }.") == "<input>:1:8-9: error: expected one of ',' ':' ';' '}' but got <identifier>");
        REQUIRE(parse(R"(&a { "\u{110000}" }.)") == "<input>:1:6-18: error: invalid unicode escape in string");
    }

    SECTION("fstring_locations") {
        parser.init(R"(f"ab{X}c{Y:>3}")", store->string_ref("<input>"));
        auto term = parser.parse_term();
        REQUIRE(term.has_value());
        auto const &str = std::get<TermFormatString>(*term);
        auto loc_str = [](Location const &loc) {
            auto oss = std::ostringstream{};
            oss << loc;
            return oss.str();
        };
        auto locs = std::vector<std::string>{loc_str(str.loc())};
        for (auto const &elem : str.elems()) {
            locs.emplace_back(loc_str(location(elem)));
        }
        // literals end before the opening brace of the next field
        REQUIRE(locs == std::vector<std::string>{"<input>:1:1-16", "<input>:1:3-5", "<input>:1:5-8", "<input>:1:8-9",
                                                 "<input>:1:9-15"});
    }

    SECTION("unicode_escapes") {
        auto parse = [&](char const *str) -> std::string {
            log.reset();
            messages.clear();
            parser.init(str, store->string_ref("<input>"));
            return to_str(parser.parse_term());
        };
        REQUIRE(parse(R"("\u{41}\u{000041}\u{10FFFF}\u{E000}")") == "\"AA\U0010FFFF\"");
        REQUIRE(parse(R"("\\u{110000}")") == R"("\\u{110000}")");
        REQUIRE(parse(R"("\u{110000}")") == "<failed>");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().second == "<input>:1:1-13: error: invalid unicode escape in string");
        REQUIRE(parse(R"("\u{D800}")") == "<failed>");
        REQUIRE(parse(R"("\u{DFFF}")") == "<failed>");
        REQUIRE(parse(R"("\u{0000041}")") == "<failed>");
        REQUIRE(parse(R"(f"a\u{110000}{X}")") == "<failed>");
        REQUIRE(messages.size() == 1);
        REQUIRE(messages.back().second == "<input>:1:3-15: error: invalid unicode escape in string");
        REQUIRE(parse(R"(f"{X}\u{D800}")") == "<failed>");
    }
}

} // namespace CppClingo::Input::Test
