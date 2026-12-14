#pragma once

// A run of the design in the editor (ADR-0009): the simulation, whether it is
// paused, and how fast simulated time passes on screen. No ImGui here, so
// designer_tests can check it without a window.
//
// Run copies the document's network into a new Simulation, at time zero;
// Stop throws the RunSession away. The document is never changed by a run.
//
//     std::vector<Problem> problems;
//     std::optional<RunSession> run = start_run(doc, problems);
//     if (!run) { show(problems); return; }
//     ...
//     update_run(*run, real_time_since_last_frame); // once per drawn frame
//
// Two clocks meet here. Real time is what the user's watch shows; simulated
// time is the simulation's own clock (SimTime, nanoseconds since the start of
// the run). A frame lives for about a microsecond of simulated time, far too
// short to see, so the editor stretches it: at the default speed one
// microsecond of simulated time takes one second of real time.

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "canvas_view.hpp"

namespace netsim::designer {

// Real time, in nanoseconds, as the engine's monotonic clock measures it.
using RealNanoseconds = std::uint64_t;

inline constexpr RealNanoseconds RealSecond = 1'000'000'000;

// Speed: simulated nanoseconds per real second.
inline constexpr SimTime DefaultSpeed = Microsecond; // 1 us of the run per second
inline constexpr SimTime MaxSpeed = Second;          // real time

// At most this much real time is turned into simulated time per drawn frame,
// so that a long pause (a debugger, a dragged window) does not make the run
// jump ahead.
inline constexpr RealNanoseconds MaxRealStep = 100'000'000; // 100 ms

// At most this many simulation events per drawn frame. A run that needs more
// is paused, so the window keeps responding (a broadcast storm, later).
inline constexpr std::uint64_t EventBudgetPerFrame = 10'000;

struct RunSession {
    Simulation simulation;
    bool paused = false;
    SimTime speed = DefaultSpeed;
    // What is left over when real time is turned into simulated time, in
    // units of 1 / RealSecond simulated nanoseconds. Carried to the next
    // frame, so that no fraction of a nanosecond is lost (see update_run).
    std::uint64_t remainder = 0;
    // Every transmission before this index has finished (arrived or been
    // dropped) and can no longer be drawn on a cable. Only moves forward.
    std::size_t first_unfinished = 0;
};

// Starts a run of the document's network. Returns empty, with the problems in
// `problems`, when validate() finds errors; warnings alone do not stop it.
[[nodiscard]] std::optional<RunSession> start_run(const design::Document& doc,
                                                  std::vector<Problem>& problems);

// The item a list of problems should select: the device or link of the first
// error. Empty Item when no error names one.
[[nodiscard]] Item first_error_item(std::span<const Problem> problems);

enum class UpdateOutcome : std::uint8_t {
    Paused,         // nothing happened
    Advanced,       // simulated time moved forward
    BudgetExceeded, // too many events this frame: the run is now paused
};

// Moves the run forward by the simulated time that matches `real_elapsed` at
// the run's speed. Does nothing while paused. real_elapsed is cut to
// MaxRealStep.
//
// The conversion is done with integers: simulated = real * speed / RealSecond,
// and the remainder of that division is kept for the next call, so 60 frames
// that add up to one second advance exactly `speed` nanoseconds, never one
// less because of rounding.
UpdateOutcome update_run(RunSession& run, RealNanoseconds real_elapsed);

// Runs exactly one event and pauses. Returns false when nothing was left.
bool step_run(RunSession& run);

// Sends a test frame from the first interface of `from` to the MAC address of
// the first interface of `to`, at the current simulated time.
[[nodiscard]] Result<void> send_test_frame(RunSession& run, DeviceId from, DeviceId to);

// --- Speed --------------------------------------------------------------------

// The speeds the editor offers, slowest first: 1, 2 and 5 times each power of
// ten, from 100 ns per second up to real time (MaxSpeed). Each step is about
// twice the one before it, so the list is evenly spread on a logarithmic scale.
[[nodiscard]] std::span<const SimTime> speed_steps();

// The index in speed_steps() of the step nearest to speed (at or below it).
[[nodiscard]] std::size_t speed_step_index(SimTime speed);

// --- What the editor shows ------------------------------------------------------

// A frame on a cable, for the animation.
struct FrameInFlight {
    std::size_t transmission = 0; // index in the record
    LinkId link{};
    Direction direction = Direction::AToB;
    float progress = 0.0f; // 0 when its first bit leaves, 1 when its last bit arrives
};

// How far along its cable a transmission is at time `now`, from 0 at its
// start to 1 at its arrival. Empty before its start, after its arrival, and
// for dropped frames, which never were on a cable.
[[nodiscard]] std::optional<float> frame_progress(const Transmission& transmission, SimTime now);

// Every frame on a cable at the run's current time. Looks only at the record
// from first_unfinished on, so a long run stays fast.
[[nodiscard]] std::vector<FrameInFlight> frames_in_flight(const RunSession& run);

// A time as seconds with nine decimals, as Wireshark shows it: 1234 ns is
// "0.000001234".
[[nodiscard]] std::string format_seconds(SimTime time);

// A speed for people: "1 us/s", "200 ns/s", "real time".
[[nodiscard]] std::string format_speed(SimTime speed);

// The outcome of a transmission at time `now`, in a word or two: "In flight",
// "Delivered", "Dropped: queue full", "Dropped: no cable".
[[nodiscard]] const char* outcome_text(const Transmission& transmission, SimTime now);

// The device at the far end of the transmission's cable, if it had one.
[[nodiscard]] std::optional<DeviceId> receiver(const Simulation& simulation,
                                               const Transmission& transmission);

} // namespace netsim::designer
