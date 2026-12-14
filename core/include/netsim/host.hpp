#pragma once

// The network stack of a host: its IPv4 addresses, ARP and its ARP cache.
//
// A host that sends an IPv4 packet first decides where the packet goes next
// (RFC 1122, section 3.3.1.1):
//
//     destination in the subnet of an interface   straight to it, on that interface
//     otherwise, with a default gateway           to the gateway
//     otherwise                                   "network is unreachable": nothing is sent
//
// Then it needs the MAC address of that next hop. If the ARP cache has it, the
// packet goes out at once in an Ethernet frame. If not, the host broadcasts an
// ARP request and keeps the packet waiting (Kurose and Ross, 8th ed., 6.4.1):
//
//     t = 0 s   request 1          the reply adds the address to the cache and
//     t = 1 s   request 2          sends every waiting packet, in order
//     t = 2 s   request 3
//     t = 3 s   give up: the waiting packets are dropped, "host unreachable"
//
// Received ARP packets follow RFC 826, "Packet Reception": an entry that is
// already in the cache is updated; a packet that asks for our address adds the
// asker to the cache and gets a reply. So the target of a request learns the
// asker's address without asking. Entries expire 60 seconds after they were
// last confirmed by an ARP packet (ADR-0012).
//
// Received IPv4 packets are checked (RFC 1812, section 5.2.2) and kept when
// they are addressed to one of the host's addresses. Hosts never forward.
//
// The code here does not know about links or the event queue. Each function
// changes the host's state and appends what the host wants done to a
// HostActions: frames to send, timers to set, failures to report. The
// simulation (simulation.cpp) carries them out. A timer is an event; one that
// no longer applies when it fires (the address was resolved, the entry was
// confirmed again) does nothing, and it carries enough data to tell.

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <variant>
#include <vector>

namespace netsim {

// Values chosen by Linux where RFC 1122 leaves a choice (ADR-0012).
inline constexpr SimTime ArpRetryInterval = 1 * Second;
inline constexpr std::uint32_t ArpMaxRequests = 3;
inline constexpr SimTime ArpEntryLifetime = 60 * Second;
inline constexpr std::size_t ArpMaxWaitingPackets = 100; // per address being resolved

// One entry of a host's ARP cache: on this interface, this IPv4 address
// belongs to this MAC address. Like `ip neigh` on Linux.
struct ArpEntry {
    std::uint32_t interface_index = 0;
    Ipv4Address address;
    MacAddress mac;
    SimTime confirmed_at = 0; // the last ARP packet that gave or repeated it
    friend constexpr bool operator==(const ArpEntry&, const ArpEntry&) = default;
};

// What the host counted. A plain struct, so tests and the editor can read it.
struct HostCounters {
    std::uint64_t ipv4_delivered = 0;        // accepted and passed up (ICMP for now)
    std::uint64_t ipv4_invalid = 0;          // failed the header checks
    std::uint64_t ipv4_not_for_us = 0;       // addressed to another host
    std::uint64_t ipv4_unknown_protocol = 0; // accepted, but no protocol to pass it to
    std::uint64_t arp_waiting_dropped = 0;   // the oldest waiting packet, when 100 wait
    friend constexpr bool operator==(const HostCounters&, const HostCounters&) = default;
};

enum class SendFailureReason : std::uint8_t {
    NetworkUnreachable, // no route: not on a subnet of the host and no gateway
    HostUnreachable,    // the next hop did not answer 3 ARP requests
};

// A packet that a host could not send. Reported to whoever asked to send it;
// for now they are kept in the simulation's list of failures.
struct SendFailure {
    SimTime time = 0;
    DeviceId device;
    Ipv4Address destination;
    std::uint8_t protocol = 0;
    std::vector<std::uint8_t> payload; // the data the packet was to carry
    SendFailureReason reason = SendFailureReason::NetworkUnreachable;
    friend bool operator==(const SendFailure&, const SendFailure&) = default;
};

// --- Internal state ---------------------------------------------------------

// Read hosts only through the functions in simulation.hpp; these types and
// functions are what simulation.cpp uses, and they can change.
namespace detail {

// An address the host is asking for with ARP, and the packets waiting for it.
struct Resolution {
    std::uint64_t number = 0; // unique within the host: tells its timers apart
    std::uint32_t interface_index = 0;
    Ipv4Address address;
    std::uint32_t requests_sent = 0;
    std::deque<std::vector<std::uint8_t>> waiting; // whole IPv4 packets, oldest first
};

struct HostState {
    // Sorted by (interface, address), never an unordered container (ADR-0003).
    std::vector<ArpEntry> arp_cache;
    std::vector<Resolution> resolutions; // sorted the same way
    std::uint64_t next_resolution_number = 1;
    std::uint16_t next_identification = 1; // the IP identification field (ADR-0012)
    HostCounters counters;
};

// Fires one second after an ARP request.
struct ArpRetryTimer {
    std::uint64_t resolution = 0; // Resolution::number
    std::uint32_t requests_sent = 0;
};

// Fires when an entry is 60 seconds old.
struct ArpExpiryTimer {
    std::uint32_t interface_index = 0;
    Ipv4Address address;
    SimTime confirmed_at = 0; // the entry's, when the timer was set
};

using HostTimer = std::variant<ArpRetryTimer, ArpExpiryTimer>;

struct FrameToSend {
    std::uint32_t interface_index = 0;
    std::vector<std::uint8_t> frame; // the Ethernet buffer, from the destination address
};

struct TimerToSet {
    SimTime time = 0;
    HostTimer timer;
};

// What a host wants done, in order.
struct HostActions {
    std::vector<FrameToSend> frames;
    std::vector<TimerToSet> timers;
    std::vector<SendFailure> failures;
};

// Every function takes the host's configuration and the current time.

// Sends an IPv4 packet with this protocol and payload (at most 1480 bytes).
void host_send_ipv4(HostState& host, const DeviceConfig& config, SimTime now,
                    Ipv4Address destination, std::uint8_t protocol,
                    std::span<const std::uint8_t> payload, HostActions& actions);

// A frame that the interface's card accepted (addressed to it, to broadcast
// or to a multicast group).
void host_receive_frame(HostState& host, const DeviceConfig& config, SimTime now,
                        std::uint32_t interface_index, std::span<const std::uint8_t> frame,
                        HostActions& actions);

void host_timer(HostState& host, const DeviceConfig& config, SimTime now, const HostTimer& timer,
                HostActions& actions);

} // namespace detail

} // namespace netsim
