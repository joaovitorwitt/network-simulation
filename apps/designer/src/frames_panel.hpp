#pragma once

// The Frames panel (#17, #31): every frame of the run, one per row, and below
// the list the packet inspector for the selected one, as in Wireshark's main
// window:
//
//     No.  Time (s)     From  To    Protocol  Length  Info                       Outcome
//     1    0.000000000  PC-1  PC-2  ARP       60      Who has 192.0.2.2? ...     Delivered
//     2    0.000001234  PC-2  PC-1  ARP       60      192.0.2.2 is at ...        Delivered
//     ---------------------------------------------------------------------------------
//     Frame 2: 60 bytes, PC-2 to PC-1           | 0000  00 00 5e 00 53 01 00 00  5e ...
//     v Ethernet II, Src: ..., Dst: ...         | 0010  08 00 06 04 00 02 00 00  5e ...
//         Destination: 00:00:5e:00:53:01        | ...
//     > Address Resolution Protocol (reply)     |
//
// The field tree (left) and the bytes (right) are linked: selecting a field
// highlights its bytes, clicking a byte selects its field. The pure parts
// (byte to field, the text of the byte view) are in frame_inspector.hpp.

#include <netsim/design/document.hpp>
#include <netsim/dissect.hpp>
#include <netsim/network_config.hpp>

#include <cstddef>
#include <optional>
#include <vector>

#include "canvas_panel.hpp"
#include "follow_view.hpp"
#include "run_session.hpp"

struct ImFont;

namespace netsim::designer {

// What the Frames panel remembers between frames. Emptied when the run ends.
struct FramesPanelState {
    // The rows of the list: indices in the run's record. All of them, or
    // only those on `only_link`. Grows as frames are sent.
    std::vector<std::size_t> rows;
    // How much of the record `rows` has looked at, so each frame adds only
    // the new transmissions.
    std::size_t rows_checked = 0;
    // Show only the frames on this link (offered when a link is selected).
    std::optional<LinkId> only_link;
    // How many rows the list had last frame, to follow new ones.
    std::size_t rows_seen = 0;

    // The selected frame (an index in the record), and its fields. Only this
    // frame is kept dissected; the visible rows are dissected as drawn.
    std::optional<std::size_t> selected_frame;
    Dissection dissection;
    // The selected field: an index in dissection.nodes.
    std::optional<std::size_t> selected_node;
    // Set when a byte click selects a field: the tree opens down to it and
    // scrolls to it, once.
    bool reveal_node = false;

    // Set by another panel (a switch's decision, #72): select this frame (an
    // index in the record) and scroll the list to it, once. Unlike a click in
    // the list, it leaves the diagram's selection alone, so the panel that
    // asked stays on screen.
    std::optional<std::size_t> show_frame;
    // The list scrolls to the selected frame on the next draw.
    bool scroll_to_selected = false;

    // Set while a packet is being followed (#95): that view replaces the list.
    std::optional<FollowState> follow;
};

// Draws the Frames panel. Selecting a frame selects its link in `canvas`, so
// the diagram highlights it. monospace may be null (the UI font is used).
void draw_frames_panel(const char* title, const design::Document& doc,
                       const std::optional<RunSession>& run, FramesPanelState& panel,
                       CanvasState& canvas, ImFont* monospace);

} // namespace netsim::designer
