#include <netsim/ethernet.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/switch.hpp>

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim::detail {

namespace {

// 01:80:c2:00:00:00 to 01:80:c2:00:00:0f: addresses that 802.1D reserves for
// protocols between a station and the switch next to it, such as STP and LLDP.
// A switch that does not run them must still not pass them on.
bool is_reserved_for_link(const MacAddress& mac) {
    return mac.bytes[0] == 0x01 && mac.bytes[1] == 0x80 && mac.bytes[2] == 0xC2 &&
           mac.bytes[3] == 0x00 && mac.bytes[4] == 0x00 && mac.bytes[5] <= 0x0F;
}

bool has_expired(const SwitchEntry& entry, SimTime now) {
    return now >= expiry_time(entry);
}

// The entry for `mac`, or the place where it would go to keep the table sorted.
std::vector<SwitchEntry>::iterator find_slot(std::vector<SwitchEntry>& table,
                                             const MacAddress& mac) {
    return std::ranges::lower_bound(table, mac, {}, &SwitchEntry::mac);
}

// Step 2: the source is behind `port`, as of `now`.
SwitchLearning learn(SwitchState& state, SimTime now, std::uint32_t port,
                     const MacAddress& source) {
    const auto slot = find_slot(state.table, source);
    if (slot == state.table.end() || slot->mac != source) {
        state.table.insert(slot, SwitchEntry{source, port, now});
        return SwitchLearning::Learned;
    }
    // Expired entries are removed before learning, so this one counts.
    const SwitchLearning learning =
        slot->port == port ? SwitchLearning::Refreshed : SwitchLearning::Moved;
    slot->port = port;
    slot->last_seen = now;
    return learning;
}

} // namespace

SwitchVerdict switch_receive_frame(SwitchState& state, SimTime now, std::uint32_t in_port,
                                   std::span<const std::uint32_t> connected_ports,
                                   std::span<const std::uint8_t> frame) {
    SwitchVerdict verdict;
    const Result<EthernetFrame> parsed = parse_ethernet_frame(frame);
    if (!parsed) {
        verdict.action = SwitchAction::DroppedMalformed;
        return verdict;
    }
    verdict.source = parsed.value().header.source;
    verdict.destination = parsed.value().header.destination;

    // 1. No station owns a group address, so this frame came from nowhere.
    if (is_multicast(verdict.source)) {
        verdict.action = SwitchAction::DroppedInvalidSource;
        return verdict;
    }

    // Forget what has aged out first, so that every entry left counts.
    std::erase_if(state.table,
                  [now](const SwitchEntry& entry) { return has_expired(entry, now); });

    // 2. Learn from the source.
    verdict.learning = learn(state, now, in_port, verdict.source);

    // 3. Frames for the link itself stop here.
    if (is_reserved_for_link(verdict.destination)) {
        verdict.action = SwitchAction::DroppedReserved;
        return verdict;
    }

    // 4. Flood what has no single known port. Broadcast is a multicast address.
    const auto slot = find_slot(state.table, verdict.destination);
    const bool known = slot != state.table.end() && slot->mac == verdict.destination;
    if (is_multicast(verdict.destination) || !known) {
        verdict.action = SwitchAction::Flooded;
        for (const std::uint32_t port : connected_ports) {
            if (port != in_port) {
                verdict.out_ports.push_back(port);
            }
        }
        return verdict;
    }

    // 5. The destination is on the segment the frame came from.
    if (slot->port == in_port) {
        verdict.action = SwitchAction::Filtered;
        return verdict;
    }

    // 6. Forward to the one port that leads there.
    verdict.action = SwitchAction::Forwarded;
    verdict.out_ports.push_back(slot->port);
    return verdict;
}

std::vector<SwitchEntry> live_entries(const SwitchState& state, SimTime now) {
    std::vector<SwitchEntry> entries;
    for (const SwitchEntry& entry : state.table) {
        if (!has_expired(entry, now)) {
            entries.push_back(entry);
        }
    }
    return entries;
}

} // namespace netsim::detail
