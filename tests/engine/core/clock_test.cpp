#include <engine/core/clock.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>

using engine::core::Nanoseconds;

// Timing tests only check lower bounds ("at least 10 ms passed"). Upper bounds
// would fail randomly on a busy machine, such as a CI runner, where the
// operating system can pause the test for longer than expected.

namespace {

constexpr Nanoseconds TenMilliseconds = 10'000'000;

void sleep_ten_milliseconds() {
    std::this_thread::sleep_for(std::chrono::milliseconds{10});
}

} // namespace

TEST_CASE("monotonic_now never goes backwards", "[core][clock]") {
    const Nanoseconds first = engine::core::monotonic_now();
    const Nanoseconds second = engine::core::monotonic_now();

    REQUIRE(second >= first);
}

TEST_CASE("to_seconds and to_milliseconds convert nanoseconds", "[core][clock]") {
    // constexpr: these checks run while compiling; a wrong result is a compile
    // error. The REQUIREs below repeat them at runtime for the test report.
    static_assert(engine::core::to_seconds(1'500'000'000) == 1.5);
    static_assert(engine::core::to_milliseconds(2'000'000) == 2.0);

    REQUIRE(engine::core::to_seconds(engine::core::NanosecondsPerSecond) == 1.0);
    REQUIRE(engine::core::to_milliseconds(500'000) == 0.5);
}

TEST_CASE("Stopwatch measures elapsed time", "[core][clock]") {
    const engine::core::Stopwatch stopwatch = engine::core::stopwatch_start();

    sleep_ten_milliseconds();

    REQUIRE(engine::core::stopwatch_elapsed(stopwatch) >= TenMilliseconds);
}

TEST_CASE("stopwatch_lap returns the elapsed time and restarts", "[core][clock]") {
    engine::core::Stopwatch stopwatch = engine::core::stopwatch_start();
    const Nanoseconds first_start = stopwatch.start;
    sleep_ten_milliseconds();

    const Nanoseconds lap = engine::core::stopwatch_lap(stopwatch);

    REQUIRE(lap >= TenMilliseconds);
    // The new start is exactly where the lap ended, so no time is lost
    // between consecutive laps.
    REQUIRE(stopwatch.start == first_start + lap);
}
