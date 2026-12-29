#include <clingo/control/solve.hh>

#include <catch2/catch_test_macros.hpp>

#include <barrier>
#include <chrono>
#include <thread>

namespace CppClingo::Test {

TEST_CASE("callback_lock") {
    auto lock = Control::CallbackLock{};
    SECTION("disabled") {
        // locking has no effect
        lock.lock();
        REQUIRE(lock.try_lock());
        lock.unlock();
    }
    SECTION("enabled") {
        // enabling acquires the lock once
        lock.enable(true);
        REQUIRE_FALSE(lock.try_lock());
        lock.unlock();
        lock.enable(true);
        REQUIRE(lock.try_lock());
        REQUIRE_FALSE(lock.try_lock());
        lock.enable(false);
        REQUIRE(lock.try_lock());
        lock.enable(true);
        REQUIRE_FALSE(lock.try_lock());
    }
#ifndef __EMSCRIPTEN__
    SECTION("contention") {
        using Clock = std::chrono::steady_clock;
        // a waiting thread must get the lock if it is taken for a moment while
        // the thread prepares to sleep (this got stuck with the semaphore of
        // libstdc++)
        constexpr auto rounds = 10000;
        constexpr auto step = 37;
        constexpr auto max_delay = 6000;
        auto count = 0;
        auto start = std::barrier{2};
        lock.enable(true);
        lock.unlock();
        auto other = std::thread{[&] {
            for (auto i = 0; i < rounds; ++i) {
                start.arrive_and_wait();
                lock.lock();
                ++count;
                lock.unlock();
            }
        }};
        for (auto i = 0; i < rounds; ++i) {
            start.arrive_and_wait();
            lock.lock();
            ++count;
            for (auto end = Clock::now() + std::chrono::nanoseconds{i * step % max_delay}; Clock::now() < end;) {
            }
            lock.unlock();
        }
        other.join();
        REQUIRE(count == 2 * rounds);
    }
#endif
}

} // namespace CppClingo::Test
