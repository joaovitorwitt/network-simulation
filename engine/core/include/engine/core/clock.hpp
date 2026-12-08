#pragma once

// Time measurement with a monotonic clock. See carcosa ADR-0008.
//
//     Stopwatch frame = stopwatch_start();
//     while (running) {
//         const f64 dt = to_seconds(stopwatch_lap(frame)); // time since last frame
//         update(dt);
//     }
//
// "Monotonic" means the clock never goes backwards: it is not affected when the
// user or the network changes the system time, which makes it the right clock
// for measuring durations. Its starting point is arbitrary (often the moment
// the computer booted), so its values only mean something when subtracted.
//
// Times are plain integers in nanoseconds (1 s = 1'000'000'000 ns). Every
// function name says its unit, because the type alone does not.

#include "engine/core/types.hpp"

namespace engine::core {

// A duration or a point in time, in nanoseconds. i64 holds about 292 years.
using Nanoseconds = i64;

inline constexpr Nanoseconds NanosecondsPerSecond = 1'000'000'000;

// The current time of the monotonic clock.
[[nodiscard]] Nanoseconds monotonic_now();

[[nodiscard]] constexpr f64 to_seconds(Nanoseconds duration) {
    return static_cast<f64>(duration) / static_cast<f64>(NanosecondsPerSecond);
}

[[nodiscard]] constexpr f64 to_milliseconds(Nanoseconds duration) {
    return static_cast<f64>(duration) / 1'000'000.0;
}

// Measures elapsed time from a starting point.
struct Stopwatch {
    Nanoseconds start;
};

// A stopwatch started now.
[[nodiscard]] Stopwatch stopwatch_start();

// Time since the stopwatch was started (or last lapped).
[[nodiscard]] Nanoseconds stopwatch_elapsed(const Stopwatch& stopwatch);

// Returns the time since the stopwatch was started (or last lapped) and
// restarts it, in one step, so no time is lost between reading and restarting.
// Typical use: the duration of each frame.
Nanoseconds stopwatch_lap(Stopwatch& stopwatch);

} // namespace engine::core
