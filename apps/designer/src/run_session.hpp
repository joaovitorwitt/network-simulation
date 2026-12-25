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
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

// A run pauses each time its record grows by this many frames (#73). Every
// frame stays in the record (the Frames panel and the capture export need
// them), about 180 bytes each plus its bytes, so a broadcast storm at full
// speed would fill the memory in minutes: the pause bounds it, and Play goes
// on for as many more.
inline constexpr std::uint64_t RecordLimitStep = 1'000'000;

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
    // update_run pauses when the record holds this many frames, and raises it
    // by RecordLimitStep.
    std::uint64_t record_limit = RecordLimitStep;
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
    RecordLimit,    // the record reached record_limit: the run is now paused
};

// Moves the run forward by the simulated time that matches `real_elapsed` at
// the run's speed. Does nothing while paused. real_elapsed is cut to
// MaxRealStep.
//
// The conversion is done with integers: simulated = real * speed / RealSecond,
// and the remainder of that division is kept for the next call, so 60 frames
// that add up to one second advance exactly `speed` nanoseconds, never one
// less because of rounding.
//
// When the record reaches record_limit, the run pauses and the limit goes up
// by RecordLimitStep (RecordLimit wins over BudgetExceeded when both happen).
UpdateOutcome update_run(RunSession& run, RealNanoseconds real_elapsed);

// Runs exactly one event and pauses. Returns false when nothing was left.
bool step_run(RunSession& run);

// Sends a test frame from the first interface of `from` to the MAC address of
// the first interface of `to`, at the current simulated time.
[[nodiscard]] Result<void> send_test_frame(RunSession& run, DeviceId from, DeviceId to);

// --- Waiting for the next frame ---------------------------------------------------

// The most events run_to_next_frame looks through before giving up.
inline constexpr std::uint64_t NextFrameEventBudget = 1'000'000;

enum class NextFrameOutcome : std::uint8_t {
    Reached,        // the run is at the moment the next frame starts
    NoneComing,     // no frame will be sent: the run did not move
    BudgetExceeded, // no frame within NextFrameEventBudget events: the run did not move
};

// Moves the run to the moment the next frame starts on a cable (or is dropped),
// and pauses it. A ping sends a request once a second, while a frame crosses a
// cable in microseconds: this skips the wait in between.
//
// Whether a frame is coming is only known by running the network, and timers
// can still be waiting when none is (an ARP entry that expires in a minute). So
// it runs the simulation event by event, and goes back to where it was if no
// frame appeared: the run stays exactly where it was. Going back costs a copy of
// the devices and the event queue, not of the record of frames, so it is as
// quick after a broadcast storm as before.
NextFrameOutcome run_to_next_frame(RunSession& run);

// --- Ping -----------------------------------------------------------------------

// Starts a ping from `from` to the address typed in `destination` ("192.0.2.2"),
// at the current simulated time, with Linux's defaults (4 requests, one a
// second). Fails when the address cannot be read, or StartPing refuses it.
[[nodiscard]] Result<void> start_ping(RunSession& run, DeviceId from, std::string_view destination);

// The address of a device's first interface that has one, without its prefix
// ("192.0.2.2"), to fill in the ping's destination when a host is picked.
// Empty when the device has none.
[[nodiscard]] std::string host_address_text(const NetworkConfig& config, DeviceId device);

// Every ping the host started, as a terminal would show them: the command,
// then what Linux's ping prints so far, and its statistics once it is over.
//
//     $ ping -c 4 192.168.1.20
//     PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.
//     64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.004 ms
//
// Empty when the host started none.
[[nodiscard]] std::string ping_terminal(const RunSession& run, DeviceId host);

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

// A speed for people: "1 us/s", "200 ns/s", "real time".
[[nodiscard]] std::string format_speed(SimTime speed);

// The outcome of a transmission at time `now`, in a word or two: "In flight",
// "Delivered", "Dropped: queue full", "Dropped: no cable".
[[nodiscard]] const char* outcome_text(const Transmission& transmission, SimTime now);

// The frame's number as Wireshark and the CLI show it, from 1. The record
// counts from 0 (Transmission::number is its position there).
[[nodiscard]] std::uint64_t frame_number(const Transmission& transmission);

// The device at the far end of the transmission's cable, if it had one.
[[nodiscard]] std::optional<DeviceId> receiver(const Simulation& simulation,
                                               const Transmission& transmission);

// --- Switches -------------------------------------------------------------------

// Who put a frame on its cable, and why: the diagram marks flooded frames
// differently from the others (Kurose and Ross, 8th ed., 6.4.3).
enum class FrameKind : std::uint8_t {
    Sent,      // a host sent it, or a router a packet of its own
    Forwarded, // a switch or a router sent it one way, toward the destination
    Flooded,   // a switch sent a copy out of every other port
};

[[nodiscard]] FrameKind frame_kind(const Simulation& simulation, const Transmission& transmission);

// One line on what a switch did with a frame and why, using the names of the
// running network:
//
//     SW-1 does not know 02:00:00:00:02:00: flooded out of port2 and port3
//     SW-1 knows 02:00:00:00:01:00 is behind port1: forwarded there only
//     SW-1 floods every broadcast frame: sent out of port2 and port3
[[nodiscard]] std::string switch_decision_text(const NetworkConfig& config,
                                               const SwitchDecision& decision);

// --- Routers --------------------------------------------------------------------

// One line on what a router did with a packet and why, using the names of the
// running network:
//
//     R-1: 198.51.100.7 matches 198.51.100.0/24 (longest of 2 matches) -> eth1, TTL 64 -> 63
//     R-1: TTL expired, sent time exceeded to 192.0.2.1
//     R-1: no route to 203.0.113.9, sent network unreachable to 192.0.2.1
[[nodiscard]] std::string router_decision_text(const NetworkConfig& config,
                                               const RouterDecision& decision);

// What the router at the far end of this frame's cable did with it: indices in
// router_decisions(). Empty while the frame is in flight, and when no router
// received an IPv4 packet in it. Two when the packet waited for ARP in vain:
// forwarded, then next hop unreachable.
[[nodiscard]] std::vector<std::size_t> arrival_decisions(const Simulation& simulation,
                                                         const Transmission& transmission);

// The route `router` used for this frame: for a packet it forwarded, or one it
// received. Empty when the frame has nothing to do with its routing table.
[[nodiscard]] std::optional<Route> route_of_frame(const Simulation& simulation, DeviceId router,
                                                  const Transmission& transmission);

// --- Why a frame went where it did ------------------------------------------

// A line for why a switch or a router sent this frame, and one for what the
// router that received it did (router_decision_text). Empty when there is
// neither: a frame a host sent, to a device that is not a router.
[[nodiscard]] std::string frame_reason(const Simulation& simulation,
                                       const Transmission& transmission);

} // namespace netsim::designer
