#pragma once

// The tables a run fills in, as the Properties panel shows them (#72): a
// switch's MAC table and its decisions, a host's ARP cache, and a router's
// routing table, ARP caches and decisions (#94). No ImGui here, so
// designer_tests can check the text of every row without a window.
//
//     MAC address        Port   Seen (s ago)    Expires in (s)
//     02:00:00:00:01:00  port1  0.000012300     299.999987700
//     02:00:00:00:02:00  port2  0.000004100     299.999995900
//
//     Time (s)     No.  Action     Ports
//     0.000006784  4    Forwarded  port2 -> port1
//     0.000000672  1    Flooded    port1 -> port2, port3
//
// Both tables are soft state (Kurose and Ross, 8th ed., 6.4.1 and 6.4.3): an
// entry lasts a fixed time after it was last confirmed, then disappears unless
// a new frame confirms it again. So each row shows how old it is and how long
// it has left, on the simulated clock (ADR-0003), never the wall clock.
//
// A table that changes while you look at it is hard to follow, so a row that
// is new or changed is highlighted for a moment of *real* time (the highlight
// is for the eye, not part of the simulation): at slow speeds the change is
// easy to spot, and at fast speeds the table simply flickers less.

#include <netsim/host.hpp>
#include <netsim/network_config.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "run_session.hpp"

namespace netsim::designer {

// --- Times ----------------------------------------------------------------------

// When an ARP entry stops counting: its expiry timer removes it at this time
// (ArpEntryLifetime after it was last confirmed).
[[nodiscard]] constexpr SimTime arp_expiry_time(const ArpEntry& entry) {
    return entry.confirmed_at + ArpEntryLifetime;
}

// How long an entry that expires at `expiry` still counts, at `now`. Empty at
// the expiry time and after it: from that moment on the entry is absent, as
// switch.hpp defines it.
[[nodiscard]] std::optional<SimTime> time_left(SimTime expiry, SimTime now);

// How long ago `since` was, in seconds as the Frames panel shows times:
// "12.300000000". Zero if `since` is in the future.
[[nodiscard]] std::string age_text(SimTime since, SimTime now);

// The time left, in the same format, or "expired".
[[nodiscard]] std::string time_left_text(SimTime expiry, SimTime now);

// --- Rows -----------------------------------------------------------------------

// One row of a switch's MAC table, column by column.
struct SwitchEntryRow {
    std::string mac;
    std::string port; // the interface's name: "port1"
    std::string age;  // since the address was last seen as a source
    std::string left; // before the entry expires
};

[[nodiscard]] SwitchEntryRow switch_entry_row(const DeviceConfig& device, const SwitchEntry& entry,
                                              SimTime now);

// One row of a host's ARP cache, column by column.
struct ArpEntryRow {
    std::string address;
    std::string mac;
    std::string interface; // "eth0"
    std::string age;       // since the last ARP packet that gave or repeated it
    std::string left;
};

[[nodiscard]] ArpEntryRow arp_entry_row(const DeviceConfig& host, const ArpEntry& entry,
                                        SimTime now);

// One decision of a switch, column by column, plus the sentences that explain
// it.
struct DecisionRow {
    std::string time;   // when the whole frame had arrived
    std::string frame;  // the number of the frame that arrived, from 1
    std::string action; // "Flooded", "Forwarded", "Filtered", "Dropped"
    std::string ports;  // "port1 -> port2, port3"; "port1 -> none"
    // What the frame's source taught the switch: "learned that
    // 02:00:00:00:01:00 is behind port1". Empty when nothing was learned.
    std::string learning;
    std::string explanation; // switch_decision_text(): why it went there
};

[[nodiscard]] DecisionRow decision_row(const NetworkConfig& config, const SwitchDecision& decision);

// One line of a router's routing table, in lookup order, like `ip route`.
struct RouteRow {
    std::string destination; // "198.51.100.0/24"
    std::string next_hop;    // "192.0.2.1", or "connected"
    std::string interface;   // "eth0"
    std::string kind;        // "connected" or "static"
};

[[nodiscard]] RouteRow route_row(const DeviceConfig& router, const Route& route);

// One decision of a router, column by column, plus the sentence that explains
// it.
struct RouterDecisionRow {
    std::string time;        // when the whole frame had arrived, or ARP gave up
    std::string frame;       // the number of the frame that arrived, from 1
    std::string action;      // "Forwarded", "Delivered", "TTL expired"...
    std::string interfaces;  // "eth0 -> eth1"; "eth0 -> none"
    std::string explanation; // router_decision_text(): why
};

[[nodiscard]] RouterDecisionRow router_decision_row(const NetworkConfig& config,
                                                    const RouterDecision& decision);

// --- Highlights -----------------------------------------------------------------

// How long a new or changed row stays highlighted, in real time.
inline constexpr RealNanoseconds HighlightDuration = 2 * RealSecond;

// What a row looked like when it last changed. `key` names the row (a MAC
// address in a switch's table; the interface and IPv4 address in an ARP
// cache); `content` is the rest of the entry, so a change of port, of MAC
// address or of the time it was confirmed is a change.
struct RowMark {
    std::string key;
    std::string content;
    RealNanoseconds changed_at = 0;
};

// What the live tables remember between drawn frames. Emptied when the run
// ends.
struct LiveTables {
    // Real time since the run started: the clock of the highlights.
    RealNanoseconds real_time = 0;
    // The rows of every device's table, as last seen.
    std::map<DeviceId, std::vector<RowMark>> marks;
    // Each switch's decisions: indices in switch_decisions(), oldest first.
    std::map<DeviceId, std::vector<std::size_t>> decisions;
    // How many of switch_decisions() `decisions` has looked at.
    std::size_t decisions_checked = 0;
    // The decision clicked last (an index in switch_decisions()), whose
    // explanation stays under the list.
    std::optional<std::size_t> selected_decision;
    // The same for each router's decisions, in router_decisions().
    std::map<DeviceId, std::vector<std::size_t>> router_decisions;
    std::size_t router_decisions_checked = 0;
    std::optional<std::size_t> selected_router_decision;
};

// The key and content of each row, as RowMark needs them.
struct RowState {
    std::string key;
    std::string content;
};

[[nodiscard]] std::vector<RowState> switch_row_states(std::span<const SwitchEntry> table);
[[nodiscard]] std::vector<RowState> arp_row_states(std::span<const ArpEntry> cache);

// Compares a table's rows with what was seen last: a new row, or one whose
// content changed, is marked as changed `now`. Rows that are gone are
// forgotten.
void mark_changes(std::vector<RowMark>& marks, std::span<const RowState> rows, RealNanoseconds now);

// How strongly to highlight the row with this key at `now`: 1 just after it
// changed, fading to 0 after HighlightDuration, 0 if there is no such row.
[[nodiscard]] float highlight(std::span<const RowMark> marks, std::string_view key,
                              RealNanoseconds now);

// Once per drawn frame during a run: adds the real time that passed, marks
// the rows that changed in every device's table and files the new decisions.
// Every device is looked at, not only the selected one, so a row that changed
// just before it was selected is still highlighted.
void update_live_tables(LiveTables& tables, const Simulation& simulation,
                        RealNanoseconds real_elapsed);

} // namespace netsim::designer
