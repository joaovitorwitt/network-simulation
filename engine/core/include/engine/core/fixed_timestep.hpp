#pragma once

// Fixed timestep: advances a simulation in equal steps, independent of the
// frame rate. See carcosa ADR-0009.
//
//     FixedTimestep timestep = make_fixed_timestep();
//     Stopwatch frame = stopwatch_start();
//     while (running) {
//         const u32 steps = fixed_timestep_advance(timestep, stopwatch_lap(frame));
//         for (u32 i = 0; i < steps; ++i) {
//             update(world, to_seconds(timestep.step)); // always the same dt
//         }
//         draw(world);
//     }
//
// Each frame, the measured frame time is added to an accumulator, and as many
// whole steps as fit are taken out of it. The remainder (less than one step)
// waits for the next frame, so no time is lost.
//
// After a long pause (a breakpoint, a dragged window) the accumulator would
// hold many steps, and running them all could take longer than the pause
// itself, making the program fall further behind every frame. So at most
// max_steps_per_frame steps run per frame; the extra time is dropped and the
// simulation briefly runs slower instead.

#include "engine/core/clock.hpp"
#include "engine/core/types.hpp"

namespace engine::core {

// 1/60 s, rounded to the nearest nanosecond.
inline constexpr Nanoseconds DefaultStep = 16'666'667;
inline constexpr u32 DefaultMaxStepsPerFrame = 5;

struct FixedTimestep {
    Nanoseconds step;        // length of one simulation step
    u32 max_steps_per_frame; // catch-up limit
    Nanoseconds accumulator; // measured time not yet simulated, always < step
};

// A timestep with an empty accumulator. step must be positive and
// max_steps_per_frame at least 1 (checked with NETSIM_ASSERT).
[[nodiscard]] FixedTimestep make_fixed_timestep(Nanoseconds step = DefaultStep,
                                                u32 max_steps_per_frame = DefaultMaxStepsPerFrame);

// Adds the measured frame time and returns how many steps to run now
// (0 to max_steps_per_frame). frame_time must not be negative.
[[nodiscard]] u32 fixed_timestep_advance(FixedTimestep& timestep, Nanoseconds frame_time);

// How far the accumulator is into the next step, from 0.0 (just took a step)
// to just below 1.0. Used later to interpolate drawing between two states.
[[nodiscard]] f64 fixed_timestep_alpha(const FixedTimestep& timestep);

} // namespace engine::core
