#pragma once

// A router and its routing table (Kurose and Ross, 8th ed., 4.2.1; RFC 1812).
//
// A router joins several subnets, one per interface. Its routing table says,
// for every destination address, which interface a packet leaves by and to
// which address on that subnet it is sent (the next hop). The table has two
// kinds of routes, as `ip route` shows them on Linux:
//
//     192.0.2.0/24 dev eth0              connected: from the address
//     198.51.100.0/24 dev eth1           192.0.2.254/24 on eth0, and so on
//     0.0.0.0/0 via 192.0.2.1 dev eth0   static: from DeviceConfig::routes
//
// A connected route has no next hop: the destination itself is on the subnet,
// so the packet goes straight to it. A static route sends the packet to a
// neighbor router; the interface is the one whose subnet holds that neighbor,
// as Linux finds it when `ip route add` is given no `dev`.
//
// Lookup is by longest prefix match: of the routes whose destination contains
// the address, the one with the longest prefix wins, because it says the most
// about where the address is (RFC 1812, 5.2.4.3). 0.0.0.0/0 contains every
// address, so it is used only when nothing else matches. A connected route
// beats a static one with the same prefix, as on Linux, where connected
// routes come first.
//
// A router is also an endpoint, like a host: it answers ARP requests and
// pings for its own addresses, with one ARP cache per interface (host.hpp).
// Like Linux (the weak host model of RFC 1122, 3.3.4.2, and the default
// arp_ignore = 0), it answers for any of its addresses whichever interface
// the request came in on.
//
// Forwarding (RFC 1812, 5.2 and 5.3; Kurose and Ross, 8th ed., 4.2). Each
// frame a router's card accepts goes through these steps, in this order:
//
//     1. ARP                         to the router's ARP code, as on a host
//     2. IPv4 header checks          RFC 1812, 5.2.2, as on a host   DroppedInvalid
//     3. one of its own addresses,   delivered to the router itself   Delivered
//        255.255.255.255 or the
//        broadcast of its subnets
//     4. sent to a link-layer        never forwarded (RFC 1812,       DroppedBroadcast
//        broadcast or multicast      5.3.4), nor IP multicast
//        address
//     5. route lookup                longest prefix match;            NoRoute
//                                    ICMP network unreachable
//     6. TTL of 1 or 0               not forwarded (RFC 1812, 5.3.1); TtlExpired
//                                    ICMP time exceeded
//     7. TTL - 1, new checksum, a new Ethernet frame to the next hop  Forwarded
//
// RFC 1812 does not order steps 5 and 6. Linux looks the route up first (in
// ip_route_input, before ip_forward reads the TTL), so a packet with TTL 1
// and no route is NoRoute; we do the same (ADR-0012). It decides which ICMP
// error the sender gets: network unreachable, not time exceeded.
//
// The errors follow the rules of host.hpp: never about an ICMP error, a
// broadcast, or a packet from no single host. Each one is a packet of the
// router's own, which adds no RouterDecision on the router that sends it.
//
// Only the Ethernet header, the TTL and the header checksum change: the IP
// addresses, the identification, the flags, the options and the data are
// the packet as it arrived. The checksum is updated incrementally (RFC 1624,
// checksum.hpp). The MAC addresses change on every hop because each frame
// only crosses one link; the IP addresses do not, because they name the two
// ends of the whole path.
//
// The next hop is resolved with ARP on the outgoing interface, exactly as a
// host does it (host.hpp): the packet waits, three requests one second
// apart, then NextHopUnreachable and an ICMP host unreachable for each
// packet that was waiting. A packet that goes out of the interface it
// came in on is forwarded; Linux would also send an ICMP redirect, which
// version 1 leaves out (ADR-0012). There is no processing delay: the new
// frame is handed to the outgoing interface when the old one has arrived.
//
// Each IPv4 packet a router handles adds a RouterDecision to the run's record,
// so the editor can say why it went where it went.

#include <netsim/host.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace netsim {

enum class RouteKind : std::uint8_t {
    Connected, // the subnet of one of the router's interfaces
    Static,    // a route from the router's configuration
};

// One line of a routing table.
struct Route {
    Ipv4Prefix destination; // host bits zero: 192.0.2.0/24
    // Where the packet is sent on the subnet: empty for a connected route, whose
    // destination is the next hop itself.
    std::optional<Ipv4Address> next_hop;
    std::uint32_t interface_index = 0; // the interface the packet leaves by
    RouteKind kind = RouteKind::Connected;
    friend constexpr bool operator==(const Route&, const Route&) = default;
};

// The routing table of a device, in lookup order: longest prefix first, then
// connected before static, then by destination address, then by interface.
// The connected routes come from the interfaces with a valid IPv4 address;
// the static ones from config.routes. A static route whose next hop is on no
// connected subnet is left out (validate() reports it as an error). For a
// host or a switch, only the connected routes.
[[nodiscard]] std::vector<Route> routing_table(const DeviceConfig& config);

// The route a packet to `destination` takes: the longest prefix that contains
// it, and on a tie a connected route before a static one, then the earlier
// route in the table. Empty when no route matches ("network is unreachable").
// The table need not be sorted; routes with a prefix longer than 32 never
// match.
[[nodiscard]] std::optional<Route> lookup_route(std::span<const Route> table,
                                                Ipv4Address destination);

// --- Decisions --------------------------------------------------------------

// What a router did with an IPv4 packet (the steps above).
enum class RouterAction : std::uint8_t {
    Forwarded,          // sent toward the next hop (or waiting for its MAC address)
    Delivered,          // for the router itself
    DroppedInvalid,     // failed the header checks
    DroppedBroadcast,   // a link-layer broadcast or multicast, or an IP multicast
    TtlExpired,         // arrived with TTL 1 or 0
    NoRoute,            // no route matches the destination
    NextHopUnreachable, // the next hop did not answer 3 ARP requests
};

// One IPv4 packet handled by one router, so the editor can say "R1:
// 198.51.100.7 matches 198.51.100.0/24, sent out eth1 to 198.51.100.7".
//
// A packet that had to wait for ARP has two decisions: Forwarded when it
// arrived, and NextHopUnreachable, with the same transmission, route and next
// hop, when the router gave up three seconds later. Linux counts it the same
// way: as forwarded, then lost on the way out.
struct RouterDecision {
    SimTime time = 0; // when the whole frame had arrived, or when ARP gave up
    DeviceId device;
    std::uint32_t in_interface = 0;
    std::uint64_t transmission = 0; // the frame's number in the record (simulation.hpp)
    RouterAction action = RouterAction::Forwarded;
    // From the header; zero when it could not be read (DroppedInvalid).
    Ipv4Address source;
    Ipv4Address destination;
    // For Forwarded and NextHopUnreachable, and for TtlExpired (the route
    // there was, since the lookup comes first); empty otherwise.
    std::optional<Route> route;
    std::optional<Ipv4Address> next_hop; // the route's next hop, or the destination itself
    std::optional<std::uint32_t> out_interface;
    std::uint8_t ttl_before = 0; // as it arrived
    std::uint8_t ttl_after = 0;  // in the forwarded packet; ttl_before when not forwarded
    // Whether the router answered with an ICMP error (time exceeded or
    // destination unreachable). The rules of host.hpp can forbid it, and
    // then the packet is dropped in silence.
    bool icmp_error_sent = false;
    friend bool operator==(const RouterDecision&, const RouterDecision&) = default;
};

// What a router counted while forwarding, one counter per action. What it
// counted as an endpoint (the packets delivered to it) is in host_counters().
struct RouterCounters {
    std::uint64_t forwarded = 0;
    std::uint64_t delivered = 0;
    std::uint64_t dropped_invalid = 0;
    std::uint64_t dropped_broadcast = 0;
    std::uint64_t ttl_expired = 0;
    std::uint64_t no_route = 0;
    std::uint64_t next_hop_unreachable = 0;
    friend constexpr bool operator==(const RouterCounters&, const RouterCounters&) = default;
};

// --- Internal state ---------------------------------------------------------

// Read routers only through the functions in simulation.hpp; these types are
// what simulation.cpp uses, and they can change.
namespace detail {

struct RouterState {
    // The router as an endpoint: its ARP caches (one per interface, since
    // entries are keyed by interface), its counters and the replies it sends.
    // Forwarded packets wait for ARP here too.
    HostState endpoint;
    std::vector<Route> table; // routing_table(config), computed once
    RouterCounters counters;
};

// A frame that the interface's card accepted (simulation.cpp checks the
// destination MAC address). Returns the decision for an IPv4 packet, with
// every field but `transmission` filled in, and nothing for ARP and other
// EtherTypes. `decision` is the index the decision will have in the record:
// the forwarded frame carries it (FrameToSend::decision), and so does the
// packet while it waits for ARP.
[[nodiscard]] std::optional<RouterDecision>
router_receive_frame(RouterState& router, const DeviceConfig& config, SimTime now,
                     std::uint32_t interface_index, std::span<const std::uint8_t> frame,
                     std::uint64_t decision, HostActions& actions);

} // namespace detail

} // namespace netsim
