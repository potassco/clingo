#include <clingo/core/logger.hh>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace CppClingo::Test {

TEST_CASE("logger") {
    using V = std::vector<std::string>;
    auto msgs = V{};
    auto log = Logger{[&msgs]([[maybe_unused]] MessageCode code, std::string_view msg) { msgs.emplace_back(msg); }};
    auto report = [&](MessageCode code) {
        if (log.check(code)) {
            log.print(code, log.message_prefix(code));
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
        REQUIRE(msgs == V{"trace", "debug", "error"});
    }
    SECTION("limit") {
        // the stderr logger reports a limited number of messages; trace,
        // debug, and error messages do not count towards the limit
        auto stderr_log = Logger{2};
        stderr_log.set_level(LogLevel::trace);
        REQUIRE(stderr_log.check(MessageCode::warn));
        REQUIRE(stderr_log.check(MessageCode::debug));
        REQUIRE(stderr_log.check(MessageCode::info_atom_undefined));
        REQUIRE(!stderr_log.check(MessageCode::warn));
        REQUIRE(stderr_log.check(MessageCode::trace));
        REQUIRE(stderr_log.check(MessageCode::error));
        // the limit only affects check
        REQUIRE(stderr_log.enabled(MessageCode::info));
        // without a checker, all enabled messages are reported
        log.set_level(LogLevel::trace);
        for (int i = 0; i < 3; ++i) {
            report(MessageCode::warn);
        }
        REQUIRE(msgs == V{"warning", "warning", "warning"});
    }
    SECTION("checker") {
        auto checked = std::vector<MessageCode>{};
        auto check_log =
            Logger{[&msgs]([[maybe_unused]] MessageCode code, std::string_view msg) { msgs.emplace_back(msg); },
                   [&checked](MessageCode code) {
                       checked.emplace_back(code);
                       if (code == MessageCode::debug) {
                           throw std::runtime_error{"check failed"};
                       }
                       return code != MessageCode::info_atom_undefined;
                   }};
        check_log.set_level(LogLevel::debug);
        check_log.enable(MessageCode::info_global_variable, false);
        // the level and disabled codes are applied before the checker
        REQUIRE(!check_log.check(MessageCode::trace));
        REQUIRE(!check_log.check(MessageCode::info_global_variable));
        REQUIRE(check_log.check(MessageCode::warn));
        REQUIRE(!check_log.check(MessageCode::info_atom_undefined));
        // exceptions thrown by the checker drop the message
        REQUIRE(!check_log.check(MessageCode::debug));
        // errors are reported without calling the checker
        REQUIRE(check_log.check(MessageCode::error));
        REQUIRE(checked == std::vector{MessageCode::warn, MessageCode::info_atom_undefined, MessageCode::debug});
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
        REQUIRE(msgs == V{"info", "info"});
    }
    SECTION("color") {
        // messages reported via a callback are never colored
        log.enable_color(true);
        REQUIRE(log.message_prefix(MessageCode::warn) == "warning");
        auto stderr_log = Logger{};
        stderr_log.enable_color(false);
        REQUIRE(stderr_log.message_prefix(MessageCode::trace) == "trace");
        stderr_log.enable_color(true);
        REQUIRE(stderr_log.message_prefix(MessageCode::trace) == "\033[32mtrace\033[0m");
        REQUIRE(stderr_log.message_prefix(MessageCode::debug) == "\033[34mdebug\033[0m");
        REQUIRE(stderr_log.message_prefix(MessageCode::info_file_included) == "\033[35minfo\033[0m");
        REQUIRE(stderr_log.message_prefix(MessageCode::warn) == "\033[33mwarning\033[0m");
        REQUIRE(stderr_log.message_prefix(MessageCode::error) == "\033[31merror\033[0m");
    }
}

TEST_CASE("logger threads") {
    SECTION("nested") {
        auto msgs = std::vector<std::string>{};
        Logger *self = nullptr;
        auto log = Logger{[&](MessageCode code, std::string_view msg) {
            msgs.emplace_back(msg);
            if (code == MessageCode::warn && self->check(MessageCode::info)) {
                // the printer may use the logger again
                self->print(MessageCode::info, "nested");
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
        auto log = Logger{limit};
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
        for (auto &thread : threads) {
            thread.join();
        }
        // the limit is respected
        REQUIRE(passed == limit);
    }
#endif
}

} // namespace CppClingo::Test
