#pragma once

// Simulated time (ADR-0003, ADR-0009).
//
// The simulation never reads the wall clock. Its time is a plain count of
// nanoseconds since the start of the run, kept in an unsigned 64-bit integer:
// integers give the same result on every platform, where floating point may
// not. 2^64 ns is about 584 years, so a run never overflows it.
//
// A nanosecond is fine enough for every link speed in version 1: one byte takes
// 800, 80 or 8 ns at 10, 100 or 1000 Mb/s.
//
//     SimTime timeout = now + 3 * Second;
//     SimTime byte_time = 80 * Nanosecond;

#include <cstdint>
#include <string>

namespace netsim {

using SimTime = std::uint64_t;

inline constexpr SimTime Nanosecond = 1;
inline constexpr SimTime Microsecond = 1'000 * Nanosecond;
inline constexpr SimTime Millisecond = 1'000 * Microsecond;
inline constexpr SimTime Second = 1'000 * Millisecond;

// A time as seconds with nine decimals, as Wireshark shows it: 1234 ns is
// "0.000001234". Integer arithmetic only, so every platform prints the same.
[[nodiscard]] std::string format_seconds(SimTime time);

} // namespace netsim
