#pragma once

// The Properties and Problems panels (#30). The editing rules (what a field
// holds, when it reaches the document) are in properties.hpp; this file only
// draws them with ImGui.
//
//     Properties                         Problems
//     PC-1  (host)                       Error    PC-2   the address 127.0.0.1 ...
//     Name     [PC-1             ]       Warning  PC-1   no interface's subnet ...
//     Address  [192.168.1.10/24  ]
//     Gateway  [none             ]       (a click on a row selects its item)
//     MAC      02:00:00:00:01:00 (eth0)
//
// In Run mode the settings are shown, not edited, and the tables the run
// fills in are listed below them (#72, live_tables.hpp): a host's ARP cache,
// as `ip neigh` would print it; a switch's MAC table, as `bridge fdb show`
// would, and what it did with each frame; a router's routing table, its ARP
// caches and what it did with each packet (#94).

#include <netsim/design/document.hpp>

#include "canvas_panel.hpp"
#include "frames_panel.hpp"
#include "live_tables.hpp"
#include "properties.hpp"
#include "run_session.hpp"

namespace netsim::designer {

// What the Properties panel needs from a run. Not owned. `run` is nullptr in
// Edit mode; the other two are used only during a run, and must then be set.
struct RunView {
    const RunSession* run = nullptr;
    LiveTables* tables = nullptr;
    // Clicking a switch's decision shows its frame there.
    FramesPanelState* frames = nullptr;
};

// The Properties panel: the selected device's or link's settings. Edits doc
// through the design operations.
void draw_properties_panel(const char* title, design::Document& doc, const Item& selection,
                           PropertiesState& state, const ProblemList& problems, const RunView& view,
                           StatusMessage& status);

// The Problems panel: what validate() finds, kept up to date as the design
// changes. A click on a problem selects its device or link.
void draw_problems_panel(const char* title, const design::Document& doc,
                         const ProblemList& problems, CanvasState& canvas);

} // namespace netsim::designer
