#include <clingo/util/print.hh>

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace CppClingo::Util::Test {

// NOLINTBEGIN(readability-magic-numbers)

TEST_CASE("output buffer", "[base]") {
    auto out = OutputBuffer{};
    SECTION("append") {
        out << "a" << 'b' << std::string_view{"c"} << 42 << -7 << 1.5;
        out.append(255, 16);
        REQUIRE(out.view() == "abc42-71.5ff");
        out.pop();
        REQUIRE(out.view() == "abc42-71.5f");
    }
    SECTION("extend") {
        out << "ab";
        auto span = out.extend(2);
        span[0] = 'c';
        span[1] = 'd';
        REQUIRE(out.view() == "abcd");
    }
    SECTION("spare and commit") {
        out << "ab";
        auto spare = out.spare(3);
        REQUIRE(spare.size() >= 3);
        spare[0] = 'c';
        REQUIRE(out.view() == "ab");
        out.commit(1);
        REQUIRE(out.view() == "abc");
    }
    SECTION("release") {
        out << "abc";
        auto vec = out.release();
        REQUIRE(vec == std::vector<char>{'a', 'b', 'c', '\0'});
        REQUIRE(out.empty());
    }
    SECTION("fill and quote") {
        out << p_fill(3, '-') << p_quoted("a\"b\n") << p_range(std::vector<int>{1, 2, 3});
        REQUIRE(out.view() == R"(---"a\"b\n"1,2,3)");
    }
    SECTION("quote control characters") {
        out << p_quoted(std::string_view{"a\0b\x1f\x7f\u00e4", 7}) << p_quoted("{\x01}", true);
        REQUIRE(out.view() == R"("a\u{0}b\u{1f}\u{7f}ä"{{\u{1}}})");
    }
}

TEST_CASE("output stream", "[base]") {
    auto stream = OutputStream{nullptr};
    SECTION("output is visible after committing") {
        stream << "a" << 1 << ' ' << 2.5;
        REQUIRE(stream.buffer().view() == "a1 2.5");
    }
    SECTION("stream and direct output keep their order") {
        stream << "a";
        stream.buffer() << "b";
        stream << "c";
        stream.commit();
        stream.buffer() << "d";
        REQUIRE(stream.buffer().view() == "abcd");
    }
    SECTION("output larger than the put area") {
        auto expected = std::string{};
        for (int i = 0; i < 10000; ++i) {
            stream << i << ' ';
            expected += std::to_string(i);
            expected += ' ';
        }
        REQUIRE(stream.buffer().view() == expected);
    }
    SECTION("output to a file") {
        // NOTE: a pointer to std::fclose as deleter loses its attributes (-Wignored-attributes)
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
        auto close = [](FILE *file) { std::ignore = std::fclose(file); };
        auto file = std::unique_ptr<FILE, decltype(close)>{std::tmpfile(), close};
        REQUIRE(file != nullptr);
        auto expected = std::string{};
        {
            auto fstream = OutputStream{file.get()};
            for (int i = 0; i < 10000; ++i) {
                fstream << i << '\n';
                expected += std::to_string(i);
                expected += '\n';
            }
            fstream.flush();
            REQUIRE(fstream.buffer().empty());
        }
        REQUIRE(std::fseek(file.get(), 0, SEEK_SET) == 0);
        auto content = std::string(expected.size() + 1, '\0');
        content.resize(std::fread(content.data(), 1, content.size(), file.get()));
        REQUIRE(content == expected);
    }
}

// NOLINTEND(readability-magic-numbers)

} // namespace CppClingo::Util::Test
