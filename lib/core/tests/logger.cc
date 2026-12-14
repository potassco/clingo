#include <clingo/core/logger.hh>

#include <catch2/catch_test_macros.hpp>

#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace CppClingo::Test {

TEST_CASE("logger") {
    using V = std::vector<std::string>;
    auto msgs = V{};
    auto log = Logger{[&msgs]([[maybe_unused]] MessageCode code, std::string_view msg) { msgs.emplace_back(msg); }, 2};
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
        // trace, debug, and error messages do not count towards the limit
        log.set_level(LogLevel::trace);
        for (int i = 0; i < 3; ++i) {
            report(MessageCode::warn);
            report(MessageCode::debug);
        }
        REQUIRE(!log.enabled(MessageCode::info));
        REQUIRE(log.enabled(MessageCode::debug));
        report(MessageCode::error);
        REQUIRE(msgs == V{"warning", "debug", "warning", "debug", "debug", "error"});
        log.reset();
        REQUIRE(log.enabled(MessageCode::info));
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
    static constexpr size_t limit = 1000;
    static constexpr int per_thread = 400;
    auto msgs = std::vector<std::string>{};
    auto mut = std::mutex{};
    Logger *self = nullptr;
    auto log = Logger{[&](MessageCode code, std::string_view msg) {
                          // NOTE: the printer has to serialize concurrent calls itself
                          {
                              auto guard = std::scoped_lock{mut};
                              msgs.emplace_back(msg);
                          }
                          if (code == MessageCode::warn && self->check(MessageCode::info)) {
                              // the printer may use the logger again
                              self->print(MessageCode::info, "nested");
                          }
                      },
                      limit};
    self = &log;
    SECTION("nested") {
        log.print(MessageCode::warn, "outer");
        REQUIRE(msgs == std::vector<std::string>{"outer", "nested"});
    }
#ifndef __EMSCRIPTEN__
    SECTION("concurrent") {
        auto threads = std::vector<std::thread>{};
        for (auto i = 0; i < 4; ++i) {
            threads.emplace_back([&log] {
                for (auto j = 0; j < per_thread; ++j) {
                    if (log.check(MessageCode::info)) {
                        log.print(MessageCode::info, "message");
                    }
                }
            });
        }
        for (auto &thread : threads) {
            thread.join();
        }
        // the limit is respected
        REQUIRE(msgs.size() == limit);
    }
#endif
}

} // namespace CppClingo::Test
