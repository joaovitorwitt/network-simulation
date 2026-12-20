#pragma once

// Following one packet (#95), in place of the Frames panel's list: the hops of
// the packet, and two of them compared field by field and byte by byte.
//
//     Following ICMP 192.0.2.10 -> 198.51.100.10, identification 0x0000   [All frames]
//     A  B  No.  Time (s)     Link           From -> To    TTL  Outcome
//     o  .  5    1.000000000  PC-A <-> SW-1  PC-A -> SW-1  64   Delivered
//     .  o  7    1.000002844  R-1 <-> SW-2   R-1 -> SW-2   63   Delivered
//     [Fields] [Bytes]
//     Field            A: frame 5           B: frame 7
//     Time to Live     64                   63                  (highlighted)

#include <netsim/design/document.hpp>
#include <netsim/packet_trace.hpp>

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "canvas_panel.hpp"
#include "packet_comparison.hpp"
#include "run_session.hpp"

struct ImFont;

namespace netsim::designer {

struct FollowState {
    PacketId id;
    // Indices in the run's record; they grow as the packet moves.
    std::vector<std::size_t> hops;
    std::vector<std::size_t> errors; // the first frame of each ICMP error about it
    std::size_t checked = 0;         // how much of the record was looked at
    // The two hops compared: positions in `hops`. The default ones until the
    // user picks.
    std::size_t first = 0;
    std::size_t second = 0;
    bool chosen = false;
    // The comparison of the frames in `compared`, computed when they change.
    std::optional<std::pair<std::size_t, std::size_t>> compared;
    std::vector<ComparedRow> rows;
    bool only_differences = false;
};

// What the user asked for in the view.
struct FollowRequest {
    bool close = false;                    // back to the list of all frames
    std::optional<std::size_t> show_frame; // and select this one there
};

[[nodiscard]] FollowRequest draw_follow_view(const design::Document& doc, const RunSession& run,
                                             FollowState& follow, CanvasState& canvas,
                                             ImFont* monospace);

} // namespace netsim::designer
