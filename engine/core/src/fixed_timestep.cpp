#include "engine/core/fixed_timestep.hpp"

#include "engine/core/assert.hpp"
#include "engine/core/clock.hpp"
#include "engine/core/types.hpp"

namespace engine::core {

FixedTimestep make_fixed_timestep(Nanoseconds step, u32 max_steps_per_frame) {
    NETSIM_ASSERT(step > 0, "the step must be positive");
    NETSIM_ASSERT(max_steps_per_frame >= 1, "at least one step per frame must be allowed");
    return FixedTimestep{
        .step = step,
        .max_steps_per_frame = max_steps_per_frame,
        .accumulator = 0,
    };
}

u32 fixed_timestep_advance(FixedTimestep& timestep, Nanoseconds frame_time) {
    NETSIM_ASSERT(frame_time >= 0, "frame time cannot be negative");
    if (frame_time > 0) {
        timestep.accumulator += frame_time;
    }

    // Integer division: whole steps that fit. The remainder stays for the next
    // frame. When the cap applies, the whole steps beyond it are dropped too,
    // but the remainder is still kept.
    const Nanoseconds whole_steps = timestep.accumulator / timestep.step;
    timestep.accumulator %= timestep.step;

    const auto max_steps = static_cast<Nanoseconds>(timestep.max_steps_per_frame);
    return static_cast<u32>(whole_steps < max_steps ? whole_steps : max_steps);
}

f64 fixed_timestep_alpha(const FixedTimestep& timestep) {
    return static_cast<f64>(timestep.accumulator) / static_cast<f64>(timestep.step);
}

} // namespace engine::core
