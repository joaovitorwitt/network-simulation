#include "engine/core/clock.hpp"

#include <chrono>

namespace engine::core {

Nanoseconds monotonic_now() {
    // steady_clock is the standard library's monotonic clock. Its tick length
    // varies by platform, so convert explicitly to nanoseconds before taking
    // the raw number with count().
    const auto since_clock_start = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(since_clock_start).count();
}

Stopwatch stopwatch_start() {
    return Stopwatch{.start = monotonic_now()};
}

Nanoseconds stopwatch_elapsed(const Stopwatch& stopwatch) {
    return monotonic_now() - stopwatch.start;
}

Nanoseconds stopwatch_lap(Stopwatch& stopwatch) {
    const Nanoseconds now = monotonic_now();
    const Nanoseconds elapsed = now - stopwatch.start;
    stopwatch.start = now;
    return elapsed;
}

} // namespace engine::core
