#pragma once

// The description of a network: which devices exist, which interfaces they
// have and which links connect them (ADR-0010). The editor, the design files,
// the CLI and the simulation all read the same NetworkConfig.
//
//     NetworkConfig config;
//     config.devices.push_back({DeviceId{1}, DeviceKind::Host, "pc1", {{"eth0", mac1}}});
//     config.devices.push_back({DeviceId{2}, DeviceKind::Host, "pc2", {{"eth0", mac2}}});
//     LinkConfig cable;
//     cable.id = LinkId{1};
//     cable.a = {DeviceId{1}, 0};   // pc1, its first interface
//     cable.b = {DeviceId{2}, 0};
//     config.links.push_back(cable);
//
//     std::vector<Problem> problems = validate(config);
//     if (has_errors(problems)) { /* cannot run */ }
//
// The network is a graph kept as two lists. Links name devices by id, never by
// pointer or by position in the list, so a device can be removed or the lists
// copied without leaving anything dangling, and the same document gives the
// same ids on every machine (ADR-0003). Ids are never reused within a document.
//
// These are plain data: nothing here checks itself when it is built. Call
// validate() before running a network. They compare with ==, member by member.

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/sim_time.hpp>

#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace netsim {

// A device's id. A struct rather than a bare std::uint32_t so that a DeviceId
// cannot be passed where a LinkId is expected, or the other way round: the
// compiler rejects it. Comparable, so ids can be keys in a std::map.
struct DeviceId {
    std::uint32_t value = 0;
    friend constexpr auto operator<=>(const DeviceId&, const DeviceId&) = default;
};

// A link's id. See DeviceId.
struct LinkId {
    std::uint32_t value = 0;
    friend constexpr auto operator<=>(const LinkId&, const LinkId&) = default;
};

// What a device is.
enum class DeviceKind : std::uint8_t {
    Host,   // a computer: it has IPv4 addresses, sends and receives (host.hpp)
    Switch, // joins cables into one network and passes frames on (switch.hpp)
    Router, // joins subnets and passes packets between them (router.hpp)
};

// One network interface of a device: a port with its own MAC address and, if
// it is configured, an IPv4 address with the length of its subnet's prefix:
// 192.0.2.1/24 is the address 192.0.2.1 on the subnet 192.0.2.0/24. As
// `ip address add 192.0.2.1/24 dev eth0` does on Linux, one value gives both.
struct InterfaceConfig {
    std::string name; // such as "eth0"
    MacAddress mac;
    std::optional<Ipv4Prefix> ipv4; // empty: no IPv4 address
    friend bool operator==(const InterfaceConfig&, const InterfaceConfig&) = default;
};

// A static route of a router: packets for `destination` go to the router at
// `next_hop`, as `ip route add 198.51.100.0/24 via 192.0.2.254` does on Linux.
// The default route is 0.0.0.0/0. The next hop must be on the subnet of one of
// the router's interfaces, and the packet leaves by that interface.
struct RouteConfig {
    Ipv4Prefix destination; // the host bits must be zero: 198.51.100.0/24
    Ipv4Address next_hop;
    friend constexpr bool operator==(const RouteConfig&, const RouteConfig&) = default;
};

struct DeviceConfig {
    DeviceId id;
    DeviceKind kind = DeviceKind::Host;
    std::string name; // shown to people; should be unique, must not be empty
    std::vector<InterfaceConfig> interfaces;
    // Where to send packets for other subnets (the default route). Empty: the
    // device reaches only the subnets of its own interfaces. Hosts only: a
    // router has a 0.0.0.0/0 route instead.
    std::optional<Ipv4Address> default_gateway;
    // Routers only: the static routes, in the order they were added. The
    // routes to the subnets of the interfaces are not stored (router.hpp).
    std::vector<RouteConfig> routes;
    friend bool operator==(const DeviceConfig&, const DeviceConfig&) = default;
};

// The usual Ethernet speeds. The value is the speed in megabits per second.
enum class LinkSpeed : std::uint16_t {
    Mbps10 = 10,
    Mbps100 = 100,
    Mbps1000 = 1000,
};

// One end of a link: a device and the index of one of its interfaces.
struct LinkEndpoint {
    DeviceId device;
    std::uint32_t interface_index = 0;
    friend constexpr bool operator==(const LinkEndpoint&, const LinkEndpoint&) = default;
};

// Defaults for a new link: gigabit Ethernet over about 100 m of cable. A
// signal crosses copper at about 2/3 of the speed of light, 2 * 10^8 m/s, so
// 100 m take 500 ns (Kurose and Ross, 8th ed., 1.4.1).
inline constexpr LinkSpeed DefaultLinkSpeed = LinkSpeed::Mbps1000;
inline constexpr SimTime DefaultPropagationDelay = 500 * Nanosecond;
inline constexpr std::uint32_t DefaultQueueCapacity = 100;

// A point-to-point cable between two interfaces. The two ends are symmetric:
// a and b only tell them apart.
struct LinkConfig {
    LinkId id;
    LinkEndpoint a;
    LinkEndpoint b;
    LinkSpeed speed = DefaultLinkSpeed;
    SimTime propagation_delay = DefaultPropagationDelay;
    std::uint32_t queue_capacity = DefaultQueueCapacity; // frames waiting to be sent
    friend constexpr bool operator==(const LinkConfig&, const LinkConfig&) = default;
};

// A whole network. Both lists are in the order the items were created.
struct NetworkConfig {
    std::vector<DeviceConfig> devices;
    std::vector<LinkConfig> links;
    friend bool operator==(const NetworkConfig&, const NetworkConfig&) = default;
};

// --- Validation ---------------------------------------------------------------

enum class ProblemKind : std::uint8_t {
    // Devices
    DuplicateDeviceId,   // an earlier device has the same id
    EmptyDeviceName,     // the name is ""
    RepeatedDeviceName,  // an earlier device has the same name (a warning)
    ZeroMacAddress,      // 00:00:00:00:00:00
    MulticastMacAddress, // a group address, which no interface may have as its own
    DuplicateMacAddress, // an earlier interface has the same MAC address
    // IPv4 settings of an interface or a device
    Ipv4PrefixTooLong,    // the prefix length is more than 32
    Ipv4ZeroAddress,      // 0.0.0.0 means "this host" and is never assigned
    Ipv4LoopbackAddress,  // 127.0.0.0/8 never leaves a host
    Ipv4MulticastAddress, // 224.0.0.0/4 names a group, not one interface
    Ipv4ReservedAddress,  // 240.0.0.0/4, with 255.255.255.255: never assigned
    Ipv4NetworkAddress,   // the subnet's own address (prefix length 30 or less)
    Ipv4BroadcastAddress, // the subnet's broadcast address (prefix length 30 or less)
    DuplicateIpv4Address, // an earlier interface has the same address (a warning)
    GatewayOutsideSubnet, // no interface's subnet contains the gateway (a warning)
    SwitchIpv4Address,    // a switch's port has an IPv4 address
    SwitchDefaultGateway, // a switch has a default gateway
    // Routers and routes
    RouterInterfaceWithoutIpv4, // a router interface has no IPv4 address (a warning)
    OverlappingRouterSubnets,   // two interfaces of one router are on overlapping subnets
    RouterDefaultGateway,       // a router has a default gateway (it uses a 0.0.0.0/0 route)
    RoutesNotOnRouter,          // a host or a switch has static routes
    RoutePrefixHostBits,        // a route's destination has host bits set: 192.0.2.1/24
    DuplicateRoutePrefix,       // an earlier route of the router has the same destination
    RouteNextHopNotConnected,   // no interface's subnet contains the next hop
    // Between devices: the interfaces on one network (all warnings)
    SubnetMismatch,     // an interface of the same network is on a different subnet
    OverlappingSubnets, // an interface of another network is on an overlapping subnet
    GatewayNotFound,    // nothing on the host's network has the gateway's address
    GatewayNotRouter,   // the gateway's address belongs to a host
    NextHopNotFound,    // nothing on the route's network has the next hop's address
    NextHopNotRouter,   // the next hop's address belongs to a host
    // Links
    DuplicateLinkId,        // an earlier link has the same id
    MissingDevice,          // an end names a device that does not exist
    MissingInterface,       // an end names an interface index the device does not have
    LinkToSameDevice,       // both ends are on one device
    InterfaceAlreadyLinked, // an earlier link already uses this interface
    SwitchLoop,             // the link closes a loop of switches (a warning)
};

enum class Severity : std::uint8_t {
    Error,   // the network cannot run
    Warning, // the network can run, but this is probably a mistake
};

// One thing wrong with a network. Exactly one of device and link is set: the
// item the problem is about, so the editor can highlight it.
struct Problem {
    ProblemKind kind = ProblemKind::DuplicateDeviceId;
    Severity severity = Severity::Error;
    std::optional<DeviceId> device;
    std::optional<LinkId> link;
    std::string message; // English, for people
};

// Checks a network and returns everything wrong with it; an empty vector means
// it can run. The order is fixed (ADR-0003): device problems first, then link
// problems, each in the order of the lists. Within one device: its id, its
// name, then each interface's MAC address and IPv4 address, then overlapping
// router subnets, then the gateway, then each static route in order.
// Within one link: its id, end a, end b, then the use of its interfaces.
//
// When two items clash (same id, same name, same MAC address, same IPv4
// address, same interface), the later one gets the problem: the earlier one
// came first and is kept. A link that names a duplicated device id refers to
// the first device with it.
//
// A device without IPv4 addresses is valid: it just cannot send IP packets.
// An IPv4 address gets at most one problem, the first of: prefix too long,
// zero, loopback, multicast, reserved, network address, broadcast address,
// duplicate. A /31 or /32 has no network or broadcast address to avoid
// (RFC 3021). The gateway is only checked against the subnets.
//
// A switch works below IP: an IPv4 address on one of its ports, or a default
// gateway, is an error (and the address is not checked any further).
//
// A router (router.hpp) has no default gateway: its default route is a
// static route to 0.0.0.0/0. An interface of a router without an IPv4 address
// is a warning, since it cannot route. Two interfaces of one router on
// overlapping subnets are an error: Linux accepts them, but then two routes
// match the same addresses and nothing says which interface is meant. Only
// routers have static routes. A route gets at most one problem, the first of:
// prefix too long, host bits set, duplicate destination, next hop outside
// every subnet of the router. The next hop must be on a connected subnet, as
// Linux requires when no interface is given ("Nexthop has invalid gateway");
// whether a device answers at that address is not checked here.
//
// Loops of switches come after the links, as warnings: running one is the
// lesson. With
// no spanning tree protocol (out of version 1), a broadcast frame that enters
// a loop is copied around it forever (Kurose and Ross, 8th ed., 6.4.3). The
// links between switches are taken in list order, each joining two groups of
// switches; a link whose two switches are already joined closes a loop and
// gets the warning, which names the switches of that loop in order, starting
// from the first one in the device list. So there is one warning per
// independent loop: two separate loops give two, two cables between the same
// switches give one, and four switches all joined to each other give three
// (six links, of which three join groups). Every other loop is made of these.
// Only links with no error of their own count.
//
// Last come the warnings that compare devices on the same network (see
// broadcast_domains below), device by device in list order: its interfaces,
// then its default gateway, then its static routes. Two interfaces of one
// network on different subnets are a SubnetMismatch; two interfaces of
// different networks on overlapping subnets are OverlappingSubnets (two of
// one router are the error above instead). A gateway or a next hop that is on
// a connected subnet must also be an address some router of that network has.
// An interface with no cable is left out of all of these, so that a network
// being drawn is not full of warnings. A host without a gateway is normal and
// gets no warning.
[[nodiscard]] std::vector<Problem> validate(const NetworkConfig& config);

// The interfaces that reach each other without a router, called a broadcast
// domain: a broadcast frame sent by one of them arrives at all the others
// (Kurose and Ross, 8th ed., 6.4.3). A cable joins its two ends, and a switch
// joins all its ports; a router's interfaces stay apart, and so do a host's. An
// interface with no cable is alone, except a switch port, which is with the
// other ports of its switch.
//
// Every interface is in exactly one domain. Domains are in the order of their
// first interface, and the interfaces of each in the order of the device list
// (ADR-0003). Links with an error are ignored.
using BroadcastDomain = std::vector<LinkEndpoint>;
[[nodiscard]] std::vector<BroadcastDomain> broadcast_domains(const NetworkConfig& config);

// True when at least one problem is an error, so the network cannot run.
[[nodiscard]] bool has_errors(std::span<const Problem> problems);

} // namespace netsim
