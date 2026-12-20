#include "live_tables.hpp"

#include <netsim/host.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "run_session.hpp"

namespace netsim::designer {

namespace {

const DeviceConfig* find_device(const NetworkConfig& config, DeviceId id) {
    const auto found = std::ranges::find(config.devices, id, &DeviceConfig::id);
    return (found != config.devices.end()) ? &*found : nullptr;
}

std::string interface_name(const DeviceConfig& device, std::uint32_t index) {
    if (index < device.interfaces.size()) {
        return device.interfaces[index].name;
    }
    return "?";
}

std::string port_name(const DeviceConfig* device, std::uint32_t port) {
    if (device != nullptr) {
        return interface_name(*device, port);
    }
    return "port " + std::to_string(port + 1);
}

std::string_view action_word(SwitchAction action) {
    switch (action) {
        case SwitchAction::Forwarded:
            return "Forwarded";
        case SwitchAction::Flooded:
            return "Flooded";
        case SwitchAction::Filtered:
            return "Filtered";
        case SwitchAction::DroppedInvalidSource:
        case SwitchAction::DroppedReserved:
        case SwitchAction::DroppedMalformed:
            return "Dropped";
    }
    return "?";
}

// "port1 -> port2, port3": where the frame came in, then where it went.
std::string ports_text(const DeviceConfig* device, const SwitchDecision& decision) {
    std::string text = port_name(device, decision.in_port);
    text += " -> ";
    if (decision.out_ports.empty()) {
        text += "none";
        return text;
    }
    for (std::size_t i = 0; i < decision.out_ports.size(); ++i) {
        if (i > 0) {
            text += ", ";
        }
        text += port_name(device, decision.out_ports[i]);
    }
    return text;
}

std::string learning_text(const DeviceConfig* device, const SwitchDecision& decision) {
    const std::string source = to_string(decision.source);
    const std::string port = port_name(device, decision.in_port);
    switch (decision.learning) {
        case SwitchLearning::None:
            return {};
        case SwitchLearning::Learned:
            return "learned that " + source + " is behind " + port;
        case SwitchLearning::Moved:
            return "learned that " + source + " moved to " + port;
        case SwitchLearning::Refreshed:
            return "saw " + source + " behind " + port + " again: its age starts over";
    }
    return {};
}

std::string_view action_word(RouterAction action) {
    switch (action) {
        case RouterAction::Forwarded:
            return "Forwarded";
        case RouterAction::Delivered:
            return "Delivered";
        case RouterAction::DroppedInvalid:
        case RouterAction::DroppedBroadcast:
            return "Dropped";
        case RouterAction::TtlExpired:
            return "TTL expired";
        case RouterAction::NoRoute:
            return "No route";
        case RouterAction::NextHopUnreachable:
            return "No ARP reply";
    }
    return "?";
}

} // namespace

std::optional<SimTime> time_left(SimTime expiry, SimTime now) {
    if (now >= expiry) {
        return std::nullopt;
    }
    return expiry - now;
}

std::string age_text(SimTime since, SimTime now) {
    return format_seconds((now > since) ? now - since : 0);
}

std::string time_left_text(SimTime expiry, SimTime now) {
    const std::optional<SimTime> left = time_left(expiry, now);
    return left.has_value() ? format_seconds(*left) : std::string{"expired"};
}

SwitchEntryRow switch_entry_row(const DeviceConfig& device, const SwitchEntry& entry, SimTime now) {
    SwitchEntryRow row;
    row.mac = to_string(entry.mac);
    row.port = interface_name(device, entry.port);
    row.age = age_text(entry.last_seen, now);
    row.left = time_left_text(expiry_time(entry), now);
    return row;
}

ArpEntryRow arp_entry_row(const DeviceConfig& host, const ArpEntry& entry, SimTime now) {
    ArpEntryRow row;
    row.address = to_string(entry.address);
    row.mac = to_string(entry.mac);
    row.interface = interface_name(host, entry.interface_index);
    row.age = age_text(entry.confirmed_at, now);
    row.left = time_left_text(arp_expiry_time(entry), now);
    return row;
}

DecisionRow decision_row(const NetworkConfig& config, const SwitchDecision& decision) {
    const DeviceConfig* device = find_device(config, decision.device);
    DecisionRow row;
    row.time = format_seconds(decision.time);
    // The record counts from 0, people from 1 (frame_number).
    row.frame = std::to_string(decision.transmission + 1);
    row.action = std::string{action_word(decision.action)};
    row.ports = ports_text(device, decision);
    row.learning = learning_text(device, decision);
    row.explanation = switch_decision_text(config, decision);
    return row;
}

RouteRow route_row(const DeviceConfig& router, const Route& route) {
    RouteRow row;
    row.destination = to_string(route.destination);
    row.next_hop =
        route.next_hop.has_value() ? to_string(*route.next_hop) : std::string{"connected"};
    row.interface = interface_name(router, route.interface_index);
    row.kind = (route.kind == RouteKind::Connected) ? "connected" : "static";
    return row;
}

RouterDecisionRow router_decision_row(const NetworkConfig& config, const RouterDecision& decision) {
    const DeviceConfig* device = find_device(config, decision.device);
    RouterDecisionRow row;
    row.time = format_seconds(decision.time);
    row.frame = std::to_string(decision.transmission + 1);
    row.action = std::string{action_word(decision.action)};
    row.interfaces = port_name(device, decision.in_interface) + " -> ";
    // A packet whose TTL ran out had a route, but did not leave.
    const bool leaves = (decision.action == RouterAction::Forwarded) ||
                        (decision.action == RouterAction::NextHopUnreachable);
    row.interfaces += (leaves && decision.out_interface.has_value())
                          ? port_name(device, *decision.out_interface)
                          : std::string{"none"};
    row.explanation = router_decision_text(config, decision);
    return row;
}

std::vector<RowState> switch_row_states(std::span<const SwitchEntry> table) {
    std::vector<RowState> rows;
    rows.reserve(table.size());
    for (const SwitchEntry& entry : table) {
        rows.push_back(RowState{
            .key = to_string(entry.mac),
            .content = std::to_string(entry.port) + ' ' + std::to_string(entry.last_seen),
        });
    }
    return rows;
}

std::vector<RowState> arp_row_states(std::span<const ArpEntry> cache) {
    std::vector<RowState> rows;
    rows.reserve(cache.size());
    for (const ArpEntry& entry : cache) {
        rows.push_back(RowState{
            .key = std::to_string(entry.interface_index) + ' ' + to_string(entry.address),
            .content = to_string(entry.mac) + ' ' + std::to_string(entry.confirmed_at),
        });
    }
    return rows;
}

void mark_changes(std::vector<RowMark>& marks, std::span<const RowState> rows,
                  RealNanoseconds now) {
    std::vector<RowMark> next;
    next.reserve(rows.size());
    for (const RowState& row : rows) {
        const auto old = std::ranges::find(marks, row.key, &RowMark::key);
        const bool same = (old != marks.end()) && (old->content == row.content);
        next.push_back(RowMark{
            .key = row.key,
            .content = row.content,
            .changed_at = same ? old->changed_at : now,
        });
    }
    marks = std::move(next);
}

float highlight(std::span<const RowMark> marks, std::string_view key, RealNanoseconds now) {
    const auto mark = std::ranges::find(marks, key, &RowMark::key);
    if (mark == marks.end() || now < mark->changed_at) {
        return 0.0f;
    }
    const RealNanoseconds since = now - mark->changed_at;
    if (since >= HighlightDuration) {
        return 0.0f;
    }
    // Presentation only: a float is fine here, the simulation never sees it.
    return 1.0f - (static_cast<float>(since) / static_cast<float>(HighlightDuration));
}

void update_live_tables(LiveTables& tables, const Simulation& simulation,
                        RealNanoseconds real_elapsed) {
    tables.real_time += real_elapsed;
    for (const DeviceConfig& device : simulation.config.devices) {
        std::vector<RowMark>& marks = tables.marks[device.id];
        if (device.kind == DeviceKind::Switch) {
            const std::vector<SwitchEntry> table =
                switch_table(simulation, device.id).value_or(std::vector<SwitchEntry>{});
            mark_changes(marks, switch_row_states(table), tables.real_time);
        } else {
            const std::span<const ArpEntry> cache =
                arp_cache(simulation, device.id).value_or(std::span<const ArpEntry>{});
            mark_changes(marks, arp_row_states(cache), tables.real_time);
        }
    }
    const std::span<const SwitchDecision> decisions = switch_decisions(simulation);
    for (std::size_t i = tables.decisions_checked; i < decisions.size(); ++i) {
        tables.decisions[decisions[i].device].push_back(i);
    }
    tables.decisions_checked = decisions.size();
    const std::span<const RouterDecision> routed = router_decisions(simulation);
    for (std::size_t i = tables.router_decisions_checked; i < routed.size(); ++i) {
        tables.router_decisions[routed[i].device].push_back(i);
    }
    tables.router_decisions_checked = routed.size();
}

} // namespace netsim::designer
