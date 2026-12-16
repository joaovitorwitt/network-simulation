#pragma once

// A learning switch (Kurose and Ross, 8th ed., 6.4.3; IEEE 802.1D).
//
// A switch joins several cables into one network. It is transparent: it never
// changes a frame and never sends frames of its own, so hosts cannot tell it is
// there. Its ports have MAC addresses only because every interface has one;
// they never appear in traffic.
//
// It works store and forward: a frame is handled when its last bit has
// arrived, and goes into the output queue of each chosen port at once (no
// processing delay in version 1). For each frame, in this order:
//
//     1. source is a group address    drop it: no station has one (Linux too)
//     2. learn                        the source is behind the incoming port,
//                                     as of now; if it was behind another
//                                     port, it moved
//     3. 01:80:c2:00:00:00 to :0f     drop it: reserved for the link itself
//                                     (802.1D 7.12.6), never forwarded
//     4. broadcast, multicast or      flood: out of every port with a cable
//        an unknown destination       except the incoming one
//     5. destination behind the       filter: the frame is already on its
//        incoming port                segment, so it is dropped
//     6. destination elsewhere        forward: out of that port only
//
// An entry of the table lasts 300 seconds after its address was last seen as
// a source (the 802.1D default, and the default ageing_time of Linux bridges).
// After that it counts as absent, and the next frame to that address is
// flooded again. Expired entries are removed when the switch handles its next
// frame; the read-only view in simulation.hpp never shows them.
//
// The table has no size limit in version 1: real switches have one, and flood
// what does not fit.

#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

inline constexpr SimTime SwitchAgeingTime = 300 * Second;

// One entry of a switch's table: frames from this address came in on this
// port. Like a line of `bridge fdb show` on Linux.
struct SwitchEntry {
    MacAddress mac;
    std::uint32_t port = 0; // the index of the interface
    SimTime last_seen = 0;  // the last frame from this address
    friend constexpr bool operator==(const SwitchEntry&, const SwitchEntry&) = default;
};

// When an entry stops counting: from this time on it is absent.
[[nodiscard]] constexpr SimTime expiry_time(const SwitchEntry& entry) {
    return entry.last_seen + SwitchAgeingTime;
}

// What a switch did with a frame.
enum class SwitchAction : std::uint8_t {
    Forwarded,            // the destination was known: sent out of its port only
    Flooded,              // broadcast, multicast or unknown: sent out of every other port
    Filtered,             // the destination is behind the incoming port: dropped
    DroppedInvalidSource, // the source was a group address
    DroppedReserved,      // the destination is reserved for the link (01:80:c2:00:00:0x)
    DroppedMalformed,     // shorter than an Ethernet header
};

// What the frame's source address did to the table.
enum class SwitchLearning : std::uint8_t {
    None,      // nothing was learned (the frame was dropped before step 2)
    Learned,   // a new entry, or one that had expired
    Moved,     // the address was behind another port
    Refreshed, // the same port as before: only the time changed
};

// One frame handled by one switch, so the editor can say why it went where it
// went: "SW-1 did not know 02:00:00:00:00:02, so it flooded ports 2 and 3".
struct SwitchDecision {
    SimTime time = 0; // when the whole frame had arrived
    DeviceId device;
    std::uint32_t in_port = 0;
    std::uint64_t transmission = 0; // the frame's number in the record (simulation.hpp)
    MacAddress source;
    MacAddress destination;
    SwitchAction action = SwitchAction::Forwarded;
    SwitchLearning learning = SwitchLearning::None;
    std::vector<std::uint32_t> out_ports; // ascending; empty when nothing was sent
    friend bool operator==(const SwitchDecision&, const SwitchDecision&) = default;
};

// --- Internal state ---------------------------------------------------------

// Read switches only through the functions in simulation.hpp; these types and
// functions are what simulation.cpp uses, and they can change.
namespace detail {

struct SwitchState {
    // Sorted by MAC address, never an unordered container (ADR-0003). May hold
    // expired entries until the next frame arrives.
    std::vector<SwitchEntry> table;
};

// What to do with one frame.
struct SwitchVerdict {
    SwitchAction action = SwitchAction::Forwarded;
    SwitchLearning learning = SwitchLearning::None;
    MacAddress source;
    MacAddress destination;
    std::vector<std::uint32_t> out_ports; // ascending
};

// Handles a frame that arrived whole on `in_port` at `now`, and updates the
// table. `connected_ports` lists, in ascending order, the ports with a cable;
// flooding uses only those.
[[nodiscard]] SwitchVerdict switch_receive_frame(SwitchState& state, SimTime now,
                                                 std::uint32_t in_port,
                                                 std::span<const std::uint32_t> connected_ports,
                                                 std::span<const std::uint8_t> frame);

// The entries that still count at `now`, sorted by MAC address.
[[nodiscard]] std::vector<SwitchEntry> live_entries(const SwitchState& state, SimTime now);

} // namespace detail

} // namespace netsim
