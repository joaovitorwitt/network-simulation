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
// ICMP echo requests get a reply; echo replies go to the host's pings
// (ping.hpp, ping.cpp). A packet for a protocol the host does not have gets
// an ICMP protocol unreachable back, as on Linux; TCP and UDP, which Linux
// has, are dropped without one until they are written (ADR-0012).
//
// ICMP errors (RFC 1812, 4.3.2; RFC 1122, 3.2.2). host_send_icmp_error()
// sends them, for a host and for a router (router.hpp), but never about:
//
//     an ICMP error                  errors about errors could go on forever;
//                                    an echo request or reply can get one
//     a packet sent to a broadcast   one packet would bring an error from
//     or multicast IP address, or    every receiver
//     in a link-layer broadcast or
//     multicast frame
//     a packet whose source is not   no one to send the error to: 0.0.0.0,
//     one host                       127.0.0.0/8, 255.255.255.255, multicast,
//                                    or the broadcast of a subnet it knows
//     a fragment other than the      only the first has the headers the
//     first                          sender needs to recognize it
//
// The error leaves with TTL 64, DF clear, and type of service 0xc0
// ("internetwork control", RFC 1812, 4.3.2.5) plus the original's TOS bits,
// as Linux sets it. Its source is the address of the interface it leaves by,
// found by looking up the original sender (RFC 1812, 4.3.2.4; Linux's default
// icmp_errors_use_inbound_ifaddr = 0), except for a packet that was
// addressed to the device itself, which is answered from that address.
// Linux limits how many errors it sends per destination (icmp_ratelimit);
// version 1 does not (ADR-0012).
//
// A packet to one of the host's own addresses never reaches a cable: it is
// delivered to the host itself, as Linux does through its loopback interface,
// at the same simulated time.
//
// The code here does not know about links or the event queue. Each function
// changes the host's state and appends what the host wants done to a
// HostActions: frames to send, timers to set, failures to report. The
// simulation (simulation.cpp) carries them out. A timer is an event; one that
// no longer applies when it fires (the address was resolved, the entry was
// confirmed again) does nothing, and it carries enough data to tell.

#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/sim_time.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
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
    std::uint64_t ipv4_delivered = 0;         // accepted and passed up (ICMP for now)
    std::uint64_t ipv4_invalid = 0;           // failed the header checks
    std::uint64_t ipv4_not_for_us = 0;        // addressed to another host
    std::uint64_t ipv4_unknown_protocol = 0;  // accepted, but no protocol to pass it to
    std::uint64_t arp_waiting_dropped = 0;    // the oldest waiting packet, when 100 wait
    std::uint64_t icmp_invalid = 0;           // too short, or a wrong checksum
    std::uint64_t icmp_echo_replies_sent = 0; // answers to echo requests
    std::uint64_t icmp_errors_sent = 0;       // destination unreachable and time exceeded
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

// A packet waiting for ARP.
struct WaitingPacket {
    std::vector<std::uint8_t> packet; // the whole IPv4 packet
    // For a packet a router forwards: its RouterDecision (router.hpp). Empty
    // for a packet the device itself sent.
    std::optional<std::uint64_t> decision;
};

// An address the host is asking for with ARP, and the packets waiting for it.
struct Resolution {
    std::uint64_t number = 0; // unique within the host: tells its timers apart
    std::uint32_t interface_index = 0;
    Ipv4Address address;
    std::uint32_t requests_sent = 0;
    std::deque<WaitingPacket> waiting; // oldest first
};

struct HostState {
    // Sorted by (interface, address), never an unordered container (ADR-0003).
    std::vector<ArpEntry> arp_cache;
    std::vector<Resolution> resolutions; // sorted the same way
    std::uint64_t next_resolution_number = 1;
    std::uint16_t next_identification = 1; // the IP identification field (ADR-0012)
    HostCounters counters;
    std::vector<PingRun> pings;             // in the order they started; never removed
    std::uint16_t next_ping_identifier = 1; // the ICMP echo identifier of the next ping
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

// Time for a ping's next request.
struct PingSendTimer {
    std::size_t run = 0; // index in HostState::pings
};

// Ten seconds after a request: if its reply has not come, it never will.
struct PingTimeoutTimer {
    std::size_t run = 0; // index in HostState::pings
    std::uint16_t sequence = 0;
};

// A packet the host sent to one of its own addresses, set for "now": it is
// received after whatever the host is doing at the moment.
struct LocalDelivery {
    std::vector<std::uint8_t> packet; // the whole IPv4 packet
};

// Something a host scheduled for itself.
using HostTimer =
    std::variant<ArpRetryTimer, ArpExpiryTimer, PingSendTimer, PingTimeoutTimer, LocalDelivery>;

struct FrameToSend {
    std::uint32_t interface_index = 0;
    std::vector<std::uint8_t> frame;       // the Ethernet buffer, from the destination address
    std::optional<std::uint64_t> decision; // WaitingPacket::decision: a forwarded packet
};

struct TimerToSet {
    SimTime time = 0;
    HostTimer timer;
};

// A forwarded packet whose next hop did not answer ARP.
struct FailedForward {
    std::uint64_t decision = 0; // its RouterDecision
    bool icmp_error_sent = false;
};

// What a host wants done, in order.
struct HostActions {
    std::vector<FrameToSend> frames;
    std::vector<TimerToSet> timers;
    std::vector<SendFailure> failures;
    // Packets the device sent itself are failures instead.
    std::vector<FailedForward> unreachable_forwards;
};

// Every function takes the host's configuration and the current time.

// A packet for the host to send.
struct OutgoingIpv4 {
    Ipv4Address destination;
    std::uint8_t protocol = 0;
    std::uint8_t ttl = Ipv4DefaultTtl;
    // Empty: the address of the interface the packet leaves by. A reply sets
    // it to the address the request was sent to.
    std::optional<Ipv4Address> source;
    // Linux sets it on what a program sends (path MTU discovery, RFC 1191) and
    // not on the echo replies the kernel itself makes.
    bool dont_fragment = false;
    std::uint8_t dscp_ecn = 0;             // the type of service byte: 0xc0 for an ICMP error
    std::span<const std::uint8_t> payload; // at most 1480 bytes
};

// Sends an IPv4 packet. A failure is appended to actions.failures and passed
// to the host's pings (ping_send_failed).
void host_send_ipv4(HostState& host, const DeviceConfig& config, SimTime now,
                    const OutgoingIpv4& packet, HostActions& actions);

// Sends a whole IPv4 packet to `next_hop` on an interface with an address: at
// once when the ARP cache has its MAC address, otherwise after ARP, waiting
// with the other packets for the same address. host_send_ipv4 ends here, and
// so does a packet a router forwards, which passes its decision.
void host_send_to_next_hop(HostState& host, const DeviceConfig& config, SimTime now,
                           std::uint32_t interface_index, Ipv4Address next_hop,
                           WaitingPacket packet, HostActions& actions);

// Whether a received packet is for this device: one of its addresses on any
// interface (RFC 1122, section 3.3.4.2, the "weak" host model Linux uses),
// the limited broadcast 255.255.255.255, or the broadcast address of one of
// its subnets.
[[nodiscard]] bool is_for_host(const DeviceConfig& config, Ipv4Address destination);

// Whether the rules above allow an ICMP error about `packet` (a valid IPv4
// packet, from its header to its total length). link_broadcast: it came in a
// frame sent to a broadcast or multicast MAC address.
[[nodiscard]] bool may_send_icmp_error(const DeviceConfig& config,
                                       std::span<const std::uint8_t> packet, bool link_broadcast);

// Sends an ICMP error of this type and code about `packet`, quoting it, when
// may_send_icmp_error() allows it. Returns whether it was sent (it may still
// wait for ARP, or fail for want of a route back).
bool host_send_icmp_error(HostState& host, const DeviceConfig& config, SimTime now,
                          std::span<const std::uint8_t> packet, bool link_broadcast,
                          std::uint8_t type, std::uint8_t code, HostActions& actions);

// Starts a ping. The command has been checked (schedule_command).
void host_start_ping(HostState& host, const DeviceConfig& config, SimTime now,
                     const StartPing& ping, HostActions& actions);

// A frame that the interface's card accepted (addressed to it, to broadcast
// or to a multicast group).
void host_receive_frame(HostState& host, const DeviceConfig& config, SimTime now,
                        std::uint32_t interface_index, std::span<const std::uint8_t> frame,
                        HostActions& actions);

void host_timer(HostState& host, const DeviceConfig& config, SimTime now, const HostTimer& timer,
                HostActions& actions);

// The ping side of the host, in ping.cpp. host.cpp calls these.

void ping_on_send_timer(HostState& host, const DeviceConfig& config, SimTime now,
                        const PingSendTimer& timer, HostActions& actions);
void ping_on_timeout(HostState& host, SimTime now, const PingTimeoutTimer& timer);
// An echo reply that reached the host, in an IPv4 packet with this TTL.
void ping_echo_reply(HostState& host, SimTime now, const IcmpEcho& reply, std::uint8_t ttl);
// A packet the host could not send; it may be one of its pings' requests.
void ping_send_failed(HostState& host, const SendFailure& failure);
// An ICMP error that reached the host, from `source`: it may be about one of its pings'
// requests. Type 3 (destination unreachable) or 11 (time exceeded).
void ping_icmp_error(HostState& host, SimTime now, Ipv4Address source, const IcmpError& error);

} // namespace detail

} // namespace netsim
