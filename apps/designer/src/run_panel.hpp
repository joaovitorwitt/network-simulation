#pragma once

// The run controls at the top of the Diagram panel, and the Frames panel
// (#17), and the Ping panel (#30). The run itself (time, speed, what is in flight) is in
// run_session.hpp.
//
//     Edit mode   [Run]
//     Run mode    [Stop] [Pause] [Step] [Next frame]  Speed [-----o----] 1 us/s   t = 0.000000420 s
//                 Send a test frame from [PC-1 v] to [PC-2 v] [Send]

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "canvas_panel.hpp"
#include "run_session.hpp"

namespace netsim::designer {

// What the run controls remember between frames.
struct RunPanelState {
    // The devices chosen in the "Send a test frame" lists.
    DeviceId send_from{};
    DeviceId send_to{};
    // Why the last Run was refused, shown in a window until it is closed.
    std::vector<Problem> problems;
    bool show_problems = false;
    // How many rows the Frames panel had last frame, to follow new ones.
    std::size_t frames_seen = 0;
    // The Ping panel: the host that pings, and the address typed.
    DeviceId ping_from{};
    std::string ping_to;
    // How long the ping output was last frame, to follow new lines.
    std::size_t ping_text_seen = 0;
};

// Draws the run controls inside the current window and acts on them: Run
// starts `run` from the document (or shows why it cannot), Stop ends it.
void draw_run_controls(const design::Document& doc, std::optional<RunSession>& run,
                       RunPanelState& panel, CanvasState& canvas, StatusMessage& status);

// The Frames panel: every frame of the run, one per row.
void draw_frames_panel(const char* title, const design::Document& doc,
                       const std::optional<RunSession>& run, RunPanelState& panel);

// The Ping panel: choose a host and an address, ping, and read the replies
// as a terminal shows them.
//
//     From [PC-1 v] to [192.168.1.20    ] [Host v] [Ping]
//     $ ping -c 4 192.168.1.20
//     PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.
//     64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.004 ms
void draw_ping_panel(const char* title, const design::Document& doc, std::optional<RunSession>& run,
                     RunPanelState& panel, StatusMessage& status);

} // namespace netsim::designer
