#include <clingo/core/logger.hh>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace CppClingo::Test {

TEST_CASE("logger") {
    using V = std::vector<std::string>;
    auto msgs = V{};
    auto log =
        Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
                   msgs.emplace_back(Logger::format(code, msg, loc, notes));
               },
               0};
    auto report = [&](MessageCode code) {
        if (log.check(code)) {
            log.print(code, "x");
        }
    };
    SECTION("level") {
        REQUIRE(!log.enabled(MessageCode::debug));
        REQUIRE(log.enabled(MessageCode::info));
        log.set_level(LogLevel::trace);
        report(MessageCode::trace);
        report(MessageCode::debug);
        log.set_level(LogLevel::error);
        report(MessageCode::warn);
        report(MessageCode::error);
        REQUIRE(msgs == V{"trace: x", "debug: x", "error: x"});
    }
    SECTION("limit") {
        // trace, debug, and error messages do not count towards the limit
        auto limit_log = Logger{nullptr, 2};
        REQUIRE(limit_log.limit() == 2);
        limit_log.set_level(LogLevel::trace);
        REQUIRE(limit_log.check(MessageCode::warn));
        REQUIRE(limit_log.check(MessageCode::debug));
        REQUIRE(limit_log.check(MessageCode::info_atom_undefined));
        REQUIRE(!limit_log.check(MessageCode::warn));
        REQUIRE(limit_log.check(MessageCode::trace));
        REQUIRE(limit_log.check(MessageCode::error));
        // the limit only affects check
        REQUIRE(limit_log.enabled(MessageCode::info));
        // setting the limit resets the count
        limit_log.set_limit(1);
        REQUIRE(limit_log.check(MessageCode::warn));
        REQUIRE(!limit_log.check(MessageCode::warn));
        // a limit of zero reports everything
        log.set_level(LogLevel::trace);
        REQUIRE(log.limit() == 0);
        for (int i = 0; i < 3; ++i) {
            report(MessageCode::warn);
        }
        REQUIRE(msgs == V{"warning: x", "warning: x", "warning: x"});
    }
    SECTION("output limit") {
        // the limit also applies to loggers with an output function
        auto out_log =
            Logger{[&msgs](MessageCode code, std::string_view msg, Location const *loc, std::span<Note const> notes) {
                msgs.emplace_back(Logger::format(code, msg, loc, notes));
            }};
        REQUIRE(out_log.limit() == default_message_limit);
        out_log.set_limit(1);
        out_log.log(MessageCode::warn, "first");
        out_log.log(MessageCode::warn, "second");
        out_log.log(MessageCode::error, "error");
        REQUIRE(msgs == V{"warning: first", "error: error"});
    }
    SECTION("enable") {
        log.enable(MessageCode::info_atom_undefined, false);
        log.enable(MessageCode::error, false);
        REQUIRE(!log.enabled(MessageCode::info_atom_undefined));
        REQUIRE(log.enabled(MessageCode::info_global_variable));
        // errors cannot be disabled
        REQUIRE(log.enabled(MessageCode::error));
        report(MessageCode::info_atom_undefined);
        report(MessageCode::info_global_variable);
        log.enable(MessageCode::info_atom_undefined, true);
        report(MessageCode::info_atom_undefined);
        REQUIRE(msgs == V{"info: x", "info: x"});
    }
    SECTION("format") {
        // messages passed to an output function are never colored
        REQUIRE(log.has_output());
        log.enable_color(true);
        REQUIRE(!log.color());
        auto stderr_log = Logger{};
        REQUIRE(!stderr_log.has_output());
        stderr_log.enable_color(false);
        REQUIRE(!stderr_log.color());
        stderr_log.enable_color(true);
        REQUIRE(stderr_log.color());
        REQUIRE(Logger::format(MessageCode::info_file_included, "x", nullptr) == "info: x");
        REQUIRE(Logger::format(MessageCode::trace, "x", nullptr, {}, true) == "\033[32mtrace\033[0m: x");
        REQUIRE(Logger::format(MessageCode::debug, "x", nullptr, {}, true) == "\033[34mdebug\033[0m: x");
        REQUIRE(Logger::format(MessageCode::info_file_included, "x", nullptr, {}, true) == "\033[35minfo\033[0m: x");
        REQUIRE(Logger::format(MessageCode::warn, "x", nullptr, {}, true) == "\033[33mwarning\033[0m: x");
        REQUIRE(Logger::format(MessageCode::error, "x", nullptr, {}, true) == "\033[31merror\033[0m: x");
        // the location comes first
        auto store = make_symbol_store(false, false);
        auto file = store->static_string("f.lp");
        auto loc = Location{Position{file, 1, 2}, Position{file, 1, 4}};
        REQUIRE(Logger::format(MessageCode::warn, "x", &loc) == "f.lp:1:2-4: warning: x");
        log.print(MessageCode::info, "y", &loc);
        REQUIRE(msgs == V{"f.lp:1:2-4: info: y"});
        // notes follow the message on lines of their own
        auto notes = std::vector<Note>{{"a\n  b", &loc}, {"c", nullptr}};
        REQUIRE(Logger::format(MessageCode::error, "x", nullptr, notes) ==
                "error: x\nf.lp:1:2-4: note: a\n  b\nnote: c");
        REQUIRE(Logger::format(MessageCode::error, "x", nullptr, std::span{notes}.first(1), true) ==
                "\033[31merror\033[0m: x\nf.lp:1:2-4: \033[36mnote\033[0m: a\n  b");
    }
    SECTION("report") {
        auto store = make_symbol_store(false, false);
        auto file = store->static_string("f.lp");
        auto loc = Location{Position{file, 1, 2}, Position{file, 1, 4}};
        {
            // notes are collected and output together with their message
            auto rep = Report{log, MessageCode::error, loc};
            rep.out() << "x";
            rep.note() << "a";
            rep.out() << "y";
            rep.note(loc) << "b" << 1;
            REQUIRE(msgs.empty());
        }
        {
            auto rep = Report{log, MessageCode::warn};
            rep.out() << "z";
        }
        REQUIRE(msgs == V{"f.lp:1:2-4: error: xy\nnote: a\nf.lp:1:2-4: note: b1", "warning: z"});
    }
}

TEST_CASE("logger threads") {
    SECTION("nested") {
        auto msgs = std::vector<std::string>{};
        Logger *self = nullptr;
        auto log = Logger{[&](MessageCode code, std::string_view msg, [[maybe_unused]] Location const *loc,
                              [[maybe_unused]] std::span<Note const> notes) {
            msgs.emplace_back(msg);
            if (code == MessageCode::warn) {
                // the output function may use the logger again
                self->log(MessageCode::info, "nested");
            }
        }};
        self = &log;
        log.print(MessageCode::warn, "outer");
        REQUIRE(msgs == std::vector<std::string>{"outer", "nested"});
    }
#ifndef __EMSCRIPTEN__
    SECTION("concurrent") {
        static constexpr size_t limit = 1000;
        static constexpr int per_thread = 400;
        // NOTE: only check is called to not print to stderr
        auto log = Logger{nullptr, limit};
        auto passed = std::atomic<size_t>{0};
        auto threads = std::vector<std::thread>{};
        for (auto i = 0; i < 4; ++i) {
            threads.emplace_back([&log, &passed] {
                for (auto j = 0; j < per_thread; ++j) {
                    if (log.check(MessageCode::info)) {
                        passed.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });
        }
        // configuring the logger while messages are checked is safe
        for (auto j = 0; j < per_thread; ++j) {
            log.enable(MessageCode::info_global_variable, j % 2 == 0);
            log.set_level(j % 2 == 0 ? LogLevel::info : LogLevel::debug);
        }
        for (auto &thread : threads) {
            thread.join();
        }
        // the limit is respected
        REQUIRE(passed == limit);
    }
#endif
}

} // namespace CppClingo::Test
