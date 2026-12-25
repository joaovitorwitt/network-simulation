#pragma once

// Queues and losses during a run (#73), as the editor shows them. No ImGui
// here, so designer_tests can check every number and sentence without a
// window.
//
// Each direction of a cable has a queue at its sending end: a frame that finds
// the sender busy waits there, and one that finds the queue full is dropped
// (Kurose and Ross, 8th ed., 1.4.2: the waiting is queuing delay, the drop is
// packet loss). The diagram draws a small bar near the sending end of each
// queue that holds frames, how full it is, and a red mark for a moment after
// the queue drops one:
//
//                 3/8
//              [###     ]            (the queue of PC-1 toward SW-1)
//     [ PC-1 ]------------------------------[ SW-1 ]
//
// When a switching loop makes a broadcast storm, the run pauses (too many
// events for one drawn frame, or too many frames recorded) and the status bar
// says why in words, naming the loop if validate() found one.

#include <netsim/network_config.hpp>
#include <netsim/simulation.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "run_session.hpp"

namespace netsim::designer {

// --- Queue bars -----------------------------------------------------------------

// How full a queue is, from 0 (empty) to 1 (full): waiting / capacity. A queue
// of capacity 0 holds nothing, so it is always 0.
[[nodiscard]] float queue_fill(const QueueView& view);

// True when the next frame that finds the sender busy will be dropped.
[[nodiscard]] bool queue_full(const QueueView& view);

// The label over a queue's bar: "3/8" (waiting / capacity).
[[nodiscard]] std::string queue_fill_text(const QueueView& view);

// The queues to draw a bar for: those with frames waiting, in the order of
// `views`. An empty queue draws nothing, so a quiet network stays clean.
[[nodiscard]] std::vector<QueueView> queues_to_draw(std::span<const QueueView> views);

// "PC-1 eth0 -> SW-1 port1": the direction of a queue, from its sending end.
[[nodiscard]] std::string queue_direction_text(const NetworkConfig& config, const QueueView& view);

// "3 of 8 waiting, 12 dropped", or "empty, 0 dropped". A frame on the wire
// is not waiting: "empty, sending" when the sender is busy with nothing
// behind it.
[[nodiscard]] std::string queue_summary(const QueueView& view);

// --- Dropped frames -------------------------------------------------------------

// How long the red mark stays at a queue after it dropped a frame, in real
// time, fading out (like the highlights of the live tables, live_tables.hpp).
inline constexpr RealNanoseconds DropMarkDuration = 2 * RealSecond;

// What the diagram remembers about one queue's drops.
struct DropMark {
    LinkId link;
    Direction direction = Direction::AToB;
    std::uint64_t dropped = 0;              // the queue's count when last looked at
    RealNanoseconds age = DropMarkDuration; // real time since its last drop
    friend bool operator==(const DropMark&, const DropMark&) = default;
};

// Once per drawn frame during a run, with every queue (queue_views()): a
// queue whose count of drops went up gets a fresh mark, the others age by
// `real_elapsed`. Pass 0 while the run is paused, so a mark stays until the
// run moves again. `marks` follows `views`: it is rebuilt when they differ in
// number (a new run).
void update_drop_marks(std::vector<DropMark>& marks, std::span<const QueueView> views,
                       RealNanoseconds real_elapsed);

// How strongly to draw a mark: 1 just after a drop, fading to 0 after
// DropMarkDuration.
[[nodiscard]] float drop_mark_strength(const DropMark& mark);

// Why a frame was dropped, using the names of the running network:
//
//     dropped by PC-1 eth0: queue full, 8 frames waiting
//     dropped by PC-1 eth0: no cable
//
// A dropped frame never had room in the queue, so the queue held exactly its
// capacity at that moment. Empty for a frame that was sent.
[[nodiscard]] std::string drop_reason(const Simulation& simulation,
                                      const Transmission& transmission);

// --- Pauses ---------------------------------------------------------------------

// The status bar's text when the run paused because one drawn frame needed
// more than EventBudgetPerFrame events. With a SwitchLoop among `problems`
// (what validate() says about the running design), the loop is named:
//
//     Paused: too many events at once. "SW-1", "SW-2" and "SW-3" form a loop: without
//     STP, a broadcast frame will circle forever (broadcast storm). Remove one
//     of its cables.
[[nodiscard]] std::string budget_pause_message(std::span<const Problem> problems);

// The status bar's text when the run paused because its record reached its
// limit (RunSession::record_limit), with `recorded` frames: a storm fills
// memory quickly. Names the loop like budget_pause_message.
[[nodiscard]] std::string record_pause_message(std::uint64_t recorded,
                                               std::span<const Problem> problems);

// A count for people, with a comma every three digits: "1,000,000".
[[nodiscard]] std::string group_digits(std::uint64_t value);

} // namespace netsim::designer
