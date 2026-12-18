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
// the request came in on. Forwarding packets between interfaces comes in a
// later issue.

#include <netsim/host.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>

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

// --- Internal state ---------------------------------------------------------

// Read routers only through the functions in simulation.hpp; these types are
// what simulation.cpp uses, and they can change.
namespace detail {

struct RouterState {
    // The router as an endpoint: its ARP caches (one per interface, since
    // entries are keyed by interface), its counters and the replies it sends.
    HostState endpoint;
};

} // namespace detail

} // namespace netsim
