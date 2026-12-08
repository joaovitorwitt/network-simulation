#include <engine/core/clock.hpp>
#include <engine/core/fixed_timestep.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>

using engine::core::FixedTimestep;
using engine::core::Nanoseconds;

// These tests feed made-up frame times, so they need no real clock and give
// the same result every run.

namespace {

// A step of 10 ns keeps the arithmetic easy to follow.
constexpr Nanoseconds Step = 10;

FixedTimestep make_test_timestep() {
    return engine::core::make_fixed_timestep(Step, 5);
}

} // namespace

TEST_CASE("make_fixed_timestep defaults to 1/60 s and 5 steps", "[core][fixed_timestep]") {
    const FixedTimestep timestep = engine::core::make_fixed_timestep();

    CHECK(timestep.step == 16'666'667);
    CHECK(timestep.max_steps_per_frame == 5);
    CHECK(timestep.accumulator == 0);
}

TEST_CASE("a frame shorter than a step runs no step and keeps the time", "[core][fixed_timestep]") {
    FixedTimestep timestep = make_test_timestep();

    REQUIRE(engine::core::fixed_timestep_advance(timestep, 6) == 0);
    CHECK(timestep.accumulator == 6);

    // The kept time is not lost: the next frame completes the step.
    REQUIRE(engine::core::fixed_timestep_advance(timestep, 6) == 1);
    CHECK(timestep.accumulator == 2);
}

TEST_CASE("a frame of several steps runs them all and keeps the remainder",
          "[core][fixed_timestep]") {
    FixedTimestep timestep = make_test_timestep();

    REQUIRE(engine::core::fixed_timestep_advance(timestep, 25) == 2);
    CHECK(timestep.accumulator == 5);
    CHECK(engine::core::fixed_timestep_alpha(timestep) == 0.5);
}

TEST_CASE("a long frame is capped at max_steps_per_frame", "[core][fixed_timestep]") {
    FixedTimestep timestep = make_test_timestep();

    // 100 steps of time, as after a pause in the debugger.
    REQUIRE(engine::core::fixed_timestep_advance(timestep, 1003) == 5);
    // The extra steps are dropped, so the next frame does not try to catch up.
    CHECK(timestep.accumulator == 3);
    CHECK(engine::core::fixed_timestep_advance(timestep, 0) == 0);
}

TEST_CASE("total steps match total time when frames vary", "[core][fixed_timestep]") {
    FixedTimestep timestep = make_test_timestep();
    const std::array<Nanoseconds, 7> frame_times = {7, 13, 10, 4, 21, 9, 16};
    Nanoseconds total_time = 0;
    Nanoseconds total_steps = 0;

    for (const Nanoseconds frame_time : frame_times) {
        total_time += frame_time;
        total_steps += engine::core::fixed_timestep_advance(timestep, frame_time);
    }

    // 80 ns of frames is exactly 8 steps, whatever the individual frame times.
    REQUIRE(total_time == 80);
    CHECK(total_steps == 8);
    CHECK(timestep.accumulator == 0);
}
