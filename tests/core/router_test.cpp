#include <netsim/arp.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::ArpEntry;
using netsim::ArpPacket;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::EtherTypeArp;
using netsim::EtherTypeIpv4;
using netsim::InterfaceConfig;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::lookup_route;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::NetworkConfig;
using netsim::Problem;
using netsim::ProblemKind;
using netsim::Result;
using netsim::Route;
using netsim::RouteConfig;
using netsim::RouteKind;
using netsim::routing_table;
using netsim::Second;
using netsim::Severity;
using netsim::Simulation;
using netsim::Transmission;
using netsim::validate;

namespace {

constexpr std::uint64_t Unlimited = 1'000'000;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr MacAddress MacR0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF0}};
constexpr MacAddress MacR1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF1}};
constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpR0 = make_ipv4_address(192, 0, 2, 254);
constexpr Ipv4Address IpB = make_ipv4_address(198, 51, 100, 1);
constexpr Ipv4Address IpR1 = make_ipv4_address(198, 51, 100, 254);

constexpr Ipv4Prefix prefix(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d,
                            std::uint8_t length) {
    return Ipv4Prefix{make_ipv4_address(a, b, c, d), length};
}

Route connected(Ipv4Prefix destination, std::uint32_t interface_index) {
    Route route;
    route.destination = destination;
    route.interface_index = interface_index;
    route.kind = RouteKind::Connected;
    return route;
}

Route via(Ipv4Prefix destination, Ipv4Address next_hop, std::uint32_t interface_index) {
    Route route;
    route.destination = destination;
    route.next_hop = next_hop;
    route.interface_index = interface_index;
    route.kind = RouteKind::Static;
    return route;
}

InterfaceConfig interface(std::string name, MacAddress mac, std::optional<Ipv4Prefix> ipv4) {
    InterfaceConfig result;
    result.name = std::move(name);
    result.mac = mac;
    result.ipv4 = ipv4;
    return result;
}

DeviceConfig host(std::uint32_t id, std::string name, MacAddress mac, Ipv4Address ip,
                  Ipv4Address gateway) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Host;
    device.name = std::move(name);
    device.interfaces.push_back(interface("eth0", mac, Ipv4Prefix{ip, 24}));
    device.default_gateway = gateway;
    return device;
}

// R: eth0 192.0.2.254/24 and eth1 198.51.100.254/24, with no static routes.
DeviceConfig router(std::uint32_t id) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Router;
    device.name = "r";
    device.interfaces.push_back(interface("eth0", MacR0, Ipv4Prefix{IpR0, 24}));
    device.interfaces.push_back(interface("eth1", MacR1, Ipv4Prefix{IpR1, 24}));
    return device;
}

LinkConfig cable(std::uint32_t id, std::uint32_t device_a, std::uint32_t interface_a,
                 std::uint32_t device_b, std::uint32_t interface_b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = {DeviceId{device_a}, interface_a};
    link.b = {DeviceId{device_b}, interface_b};
    return link;
}

// A (192.0.2.1/24, device 1, gateway R) on R's eth0; R is device 2.
NetworkConfig host_and_router() {
    NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA, IpR0));
    config.devices.push_back(router(2));
    config.links.push_back(cable(1, 1, 0, 2, 0));
    return config;
}

std::vector<Problem> problems_of(const DeviceConfig& device) {
    NetworkConfig config;
    config.devices.push_back(device);
    return validate(config);
}

void require_one_problem(const std::vector<Problem>& problems, ProblemKind kind,
                         Severity severity = Severity::Error) {
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == kind);
    CHECK(problems[0].severity == severity);
    CHECK(problems[0].device == DeviceId{2});
    CHECK_FALSE(problems[0].message.empty());
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = netsim::create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

// The ARP packet in a frame, or one with operation 0 when there is none.
ArpPacket arp_in(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    if (!frame || frame.value().header.ether_type != EtherTypeArp) {
        return ArpPacket{};
    }
    const Result<ArpPacket> arp = netsim::parse_arp_packet(frame.value().payload);
    return arp ? arp.value() : ArpPacket{};
}

struct EchoInFrame {
    bool found = false; // false: the frame carries no echo
    MacAddress ethernet_source;
    netsim::Ipv4Header ip;
    bool is_reply = false;
};

EchoInFrame echo_in(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    if (!frame || frame.value().header.ether_type != EtherTypeIpv4) {
        return EchoInFrame{};
    }
    const Result<netsim::Ipv4Packet> packet = netsim::parse_ipv4_packet(frame.value().payload);
    if (!packet) {
        return EchoInFrame{};
    }
    const Result<netsim::IcmpMessage> message = netsim::parse_icmp_message(packet.value().payload);
    if (!message) {
        return EchoInFrame{};
    }
    const Result<netsim::IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
    if (!echo) {
        return EchoInFrame{};
    }
    EchoInFrame result;
    result.found = true;
    result.ethernet_source = frame.value().header.source;
    result.ip = packet.value().received.header;
    result.is_reply = echo.value().is_reply;
    return result;
}

// Pings `destination` once from A and runs until the ping is over.
Simulation ping_once_from_a(Ipv4Address destination) {
    Simulation sim = start(host_and_router());
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = destination;
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 20 * Second, Unlimited);
    return sim;
}

// The interface of the route lookup_route picks, or nothing.
std::optional<std::uint32_t> interface_of(std::span<const Route> table, Ipv4Address destination) {
    const std::optional<Route> route = lookup_route(table, destination);
    if (!route) {
        return std::nullopt;
    }
    return route->interface_index;
}

// An Ethernet frame carrying an ARP packet.
std::vector<std::uint8_t> arp_frame(const MacAddress& destination, const ArpPacket& arp) {
    netsim::EthernetHeader header;
    header.destination = destination;
    header.source = arp.sender_mac;
    header.ether_type = EtherTypeArp;
    Result<std::vector<std::uint8_t>> frame =
        netsim::build_ethernet_frame(header, netsim::build_arp_packet(arp));
    REQUIRE(frame);
    return std::move(frame.value());
}

} // namespace

// --- Longest prefix match ------------------------------------------------------------

TEST_CASE("lookup_route picks the longest matching prefix", "[router]") {
    const Ipv4Address gateway = make_ipv4_address(192, 0, 2, 1);
    const std::vector<Route> table{
        via(prefix(0, 0, 0, 0, 0), gateway, 0),
        via(prefix(10, 1, 0, 0, 16), gateway, 1),
        via(prefix(10, 1, 2, 0, 24), gateway, 2),
        via(prefix(10, 1, 2, 3, 32), gateway, 3),
    };
    CHECK(interface_of(table, make_ipv4_address(10, 1, 2, 3)) == 3U);    // the /32
    CHECK(interface_of(table, make_ipv4_address(10, 1, 2, 4)) == 2U);    // the /24 beats the /16
    CHECK(interface_of(table, make_ipv4_address(10, 1, 9, 9)) == 1U);    // the /16 beats the /0
    CHECK(interface_of(table, make_ipv4_address(203, 0, 113, 1)) == 0U); // only the /0
}

TEST_CASE("lookup_route finds nothing when no prefix matches", "[router]") {
    const std::vector<Route> table{connected(prefix(192, 0, 2, 0, 24), 0)};
    CHECK_FALSE(lookup_route(table, make_ipv4_address(198, 51, 100, 1)).has_value());
    CHECK_FALSE(lookup_route({}, make_ipv4_address(192, 0, 2, 1)).has_value());
}

TEST_CASE("lookup_route prefers a connected route to a static one of the same length", "[router]") {
    // The static route comes first in the table: the order does not matter.
    const std::vector<Route> table{
        via(prefix(192, 0, 2, 0, 24), make_ipv4_address(198, 51, 100, 1), 1),
        connected(prefix(192, 0, 2, 0, 24), 0),
    };
    CHECK(lookup_route(table, make_ipv4_address(192, 0, 2, 7)) ==
          connected(prefix(192, 0, 2, 0, 24), 0));
}

TEST_CASE("lookup_route follows the forwarding table of Kurose and Ross, 4.2.1", "[router]") {
    // Prefix                        Link interface
    // 11001000 00010111 00010       0     200.23.16.0/21
    // 11001000 00010111 00011000    1     200.23.24.0/24
    // 11001000 00010111 00011       2     200.23.24.0/21
    // Otherwise                     3
    const Ipv4Address next = make_ipv4_address(192, 0, 2, 1);
    const std::vector<Route> table{
        via(prefix(200, 23, 16, 0, 21), next, 0),
        via(prefix(200, 23, 24, 0, 24), next, 1),
        via(prefix(200, 23, 24, 0, 21), next, 2),
        via(prefix(0, 0, 0, 0, 0), next, 3),
    };
    struct Case {
        Ipv4Address destination;
        std::uint32_t interface_index;
    };
    const std::vector<Case> cases{
        // The book's two examples.
        {make_ipv4_address(200, 23, 22, 161), 0}, // 11001000 00010111 00010110 10100001
        {make_ipv4_address(200, 23, 24, 170), 1}, // matches 1 and 2; the longer one wins
        {make_ipv4_address(200, 23, 16, 0), 0},   {make_ipv4_address(200, 23, 23, 255), 0},
        {make_ipv4_address(200, 23, 25, 1), 2},   {make_ipv4_address(200, 23, 31, 255), 2},
        {make_ipv4_address(200, 23, 32, 0), 3},   {make_ipv4_address(200, 23, 15, 255), 3},
    };
    for (const Case& c : cases) {
        INFO(netsim::to_string(c.destination));
        CHECK(interface_of(table, c.destination) == c.interface_index);
    }
}

// --- The table -------------------------------------------------------------------------

TEST_CASE("A router's table lists connected and static routes in lookup order", "[router]") {
    DeviceConfig r = router(2);
    r.routes.push_back(RouteConfig{prefix(0, 0, 0, 0, 0), IpA});
    r.routes.push_back(RouteConfig{prefix(203, 0, 113, 0, 24), IpB});
    const std::vector<Route> expected{
        connected(prefix(192, 0, 2, 0, 24), 0),
        connected(prefix(198, 51, 100, 0, 24), 1),
        via(prefix(203, 0, 113, 0, 24), IpB, 1),
        via(prefix(0, 0, 0, 0, 0), IpA, 0),
    };
    CHECK(routing_table(r) == expected);
}

TEST_CASE("A host's table has only its connected routes", "[router]") {
    const DeviceConfig a = host(1, "a", MacA, IpA, IpR0);
    const std::vector<Route> expected{connected(prefix(192, 0, 2, 0, 24), 0)};
    CHECK(routing_table(a) == expected);
}

// --- Validation ------------------------------------------------------------------------

TEST_CASE("A router with two subnets and a default route is valid", "[router]") {
    NetworkConfig config = host_and_router();
    config.devices[1].routes.push_back(RouteConfig{prefix(0, 0, 0, 0, 0), IpB});
    CHECK(validate(config).empty());
}

TEST_CASE("A router interface without an IPv4 address is a warning", "[router]") {
    DeviceConfig r = router(2);
    r.interfaces.push_back(interface("eth2", MacB, std::nullopt));
    require_one_problem(problems_of(r), ProblemKind::RouterInterfaceWithoutIpv4, Severity::Warning);
}

TEST_CASE("Two router interfaces on overlapping subnets are an error", "[router]") {
    DeviceConfig r = router(2);
    r.interfaces[1].ipv4 = prefix(192, 0, 2, 200, 25); // inside eth0's 192.0.2.0/24
    const std::vector<Problem> problems = problems_of(r);
    require_one_problem(problems, ProblemKind::OverlappingRouterSubnets);
    CHECK(problems[0].message.find("eth1") != std::string::npos);
}

TEST_CASE("A router with a default gateway is an error", "[router]") {
    DeviceConfig r = router(2);
    r.default_gateway = IpA;
    require_one_problem(problems_of(r), ProblemKind::RouterDefaultGateway);
}

TEST_CASE("Hosts and switches have no static routes", "[router]") {
    DeviceConfig a = host(2, "a", MacA, IpA, IpR0);
    a.routes.push_back(RouteConfig{prefix(0, 0, 0, 0, 0), IpR0});
    require_one_problem(problems_of(a), ProblemKind::RoutesNotOnRouter);

    DeviceConfig sw;
    sw.id = DeviceId{2};
    sw.kind = DeviceKind::Switch;
    sw.name = "sw";
    sw.interfaces.push_back(interface("port0", MacB, std::nullopt));
    sw.routes.push_back(RouteConfig{prefix(0, 0, 0, 0, 0), IpR0});
    require_one_problem(problems_of(sw), ProblemKind::RoutesNotOnRouter);
}

TEST_CASE("A route destination with host bits set is an error", "[router]") {
    DeviceConfig r = router(2);
    r.routes.push_back(RouteConfig{prefix(203, 0, 113, 1, 24), IpA});
    const std::vector<Problem> problems = problems_of(r);
    require_one_problem(problems, ProblemKind::RoutePrefixHostBits);
    CHECK(problems[0].message.find("203.0.113.0/24") != std::string::npos);
}

TEST_CASE("A route prefix longer than 32 is an error", "[router]") {
    DeviceConfig r = router(2);
    r.routes.push_back(RouteConfig{prefix(203, 0, 113, 0, 33), IpA});
    require_one_problem(problems_of(r), ProblemKind::Ipv4PrefixTooLong);
}

TEST_CASE("Two routes to the same prefix are an error on the later one", "[router]") {
    DeviceConfig r = router(2);
    r.routes.push_back(RouteConfig{prefix(203, 0, 113, 0, 24), IpA});
    r.routes.push_back(RouteConfig{prefix(203, 0, 113, 0, 24), IpB});
    const std::vector<Problem> problems = problems_of(r);
    require_one_problem(problems, ProblemKind::DuplicateRoutePrefix);
    CHECK(problems[0].message.find("route 1") != std::string::npos);
}

TEST_CASE("A route whose next hop is not on a connected subnet is an error", "[router]") {
    DeviceConfig r = router(2);
    r.routes.push_back(RouteConfig{prefix(0, 0, 0, 0, 0), make_ipv4_address(203, 0, 113, 1)});
    require_one_problem(problems_of(r), ProblemKind::RouteNextHopNotConnected);
}

TEST_CASE("A route whose next hop is the router itself is an error", "[router]") {
    DeviceConfig r = router(2);
    r.routes.push_back(RouteConfig{prefix(0, 0, 0, 0, 0), IpR1});
    require_one_problem(problems_of(r), ProblemKind::RouteNextHopNotConnected);
}

// --- The router as an endpoint --------------------------------------------------------

TEST_CASE("A router answers ARP and a ping for its address on the cable", "[router]") {
    const Simulation sim = ping_once_from_a(IpR0);
    const std::span<const Transmission> record = netsim::transmissions(sim);
    REQUIRE(record.size() == 4);

    const ArpPacket request = arp_in(record[0]);
    const ArpPacket reply = arp_in(record[1]);
    CHECK(record[0].sender == DeviceId{1});
    CHECK(request.target_ip == IpR0);
    CHECK(record[1].sender == DeviceId{2});
    CHECK(reply.operation == netsim::ArpOperationReply);
    CHECK(reply.sender_mac == MacR0);
    CHECK(reply.sender_ip == IpR0);
    CHECK(reply.target_mac == MacA);
    CHECK(reply.target_ip == IpA);

    const EchoInFrame echo_request = echo_in(record[2]);
    const EchoInFrame echo_reply = echo_in(record[3]);
    REQUIRE(echo_request.found);
    REQUIRE(echo_reply.found);
    CHECK_FALSE(echo_request.is_reply);
    CHECK(echo_reply.is_reply);
    CHECK(echo_reply.ethernet_source == MacR0);
    CHECK(echo_reply.ip.source == IpR0);
    CHECK(echo_reply.ip.destination == IpA);
    CHECK(echo_reply.ip.ttl == 64);

    const std::span<const netsim::PingRun> runs =
        netsim::ping_runs(sim, DeviceId{1}).value_or(std::span<const netsim::PingRun>{});
    REQUIRE(runs.size() == 1);
    REQUIRE(runs[0].probes.size() == 1);
    CHECK(runs[0].probes[0].outcome == netsim::PingOutcome::Reply);
}

TEST_CASE("A router answers a ping to its other interface's address", "[router]") {
    // A sends to its gateway, R's eth0, a packet for R's eth1 address. Weak
    // host model: R takes it as its own and answers from that address.
    const Simulation sim = ping_once_from_a(IpR1);
    const std::span<const Transmission> record = netsim::transmissions(sim);
    REQUIRE(record.size() == 4);

    const ArpPacket request = arp_in(record[0]);
    CHECK(request.target_ip == IpR0); // the gateway, not the destination

    const EchoInFrame echo_reply = echo_in(record[3]);
    REQUIRE(echo_reply.found);
    CHECK(echo_reply.is_reply);
    CHECK(echo_reply.ethernet_source == MacR0);
    CHECK(echo_reply.ip.source == IpR1);
    CHECK(echo_reply.ip.destination == IpA);

    const netsim::HostCounters counters =
        netsim::host_counters(sim, DeviceId{2}).value_or(netsim::HostCounters{});
    CHECK(counters.icmp_echo_replies_sent == 1);
    CHECK(netsim::ping_runs(sim, DeviceId{2}) == std::nullopt); // a router runs no pings
}

TEST_CASE("A router answers ARP for its other interface's address", "[router]") {
    Simulation sim = start(host_and_router());
    auto& r = std::get<netsim::detail::RouterState>(sim.devices[1].state);
    const DeviceConfig& r_config = sim.config.devices[1];

    netsim::detail::HostActions actions;
    const ArpPacket request = netsim::make_arp_request(MacA, IpA, IpR1);
    netsim::detail::host_receive_frame(r.endpoint, r_config, 0, 0,
                                       arp_frame(netsim::BroadcastMac, request), actions);
    REQUIRE(actions.frames.size() == 1);
    CHECK(actions.frames[0].interface_index == 0);
    const Result<netsim::EthernetFrame> frame =
        netsim::parse_ethernet_frame(actions.frames[0].frame);
    REQUIRE(frame);
    const Result<ArpPacket> reply = netsim::parse_arp_packet(frame.value().payload);
    REQUIRE(reply);
    CHECK(reply.value().sender_mac == MacR0); // the interface it came in on
    CHECK(reply.value().sender_ip == IpR1);   // the address asked for
}

TEST_CASE("A router keeps one ARP cache per interface", "[router]") {
    Simulation sim = start(host_and_router());
    auto& r = std::get<netsim::detail::RouterState>(sim.devices[1].state);
    const DeviceConfig& r_config = sim.config.devices[1];

    // 192.0.2.1 asks on eth0; then a device with another MAC address claims
    // 192.0.2.1 on eth1.
    netsim::detail::HostActions actions;
    netsim::detail::host_receive_frame(
        r.endpoint, r_config, 0, 0,
        arp_frame(netsim::BroadcastMac, netsim::make_arp_request(MacA, IpA, IpR0)), actions);
    netsim::detail::host_receive_frame(
        r.endpoint, r_config, 0, 1,
        arp_frame(netsim::BroadcastMac, netsim::make_arp_request(MacB, IpA, IpR1)), actions);
    const std::vector<ArpEntry> expected{
        ArpEntry{0, IpA, MacA, 0},
        ArpEntry{1, IpA, MacB, 0},
    };
    CHECK(r.endpoint.arp_cache == expected);

    // A reply to 192.0.2.1 follows the connected route out of eth0, to the
    // address learned there.
    netsim::detail::HostActions send_actions;
    netsim::detail::OutgoingIpv4 packet;
    packet.destination = IpA;
    packet.protocol = netsim::Ipv4ProtocolIcmp;
    const std::vector<std::uint8_t> payload{1, 2, 3, 4};
    packet.payload = payload;
    netsim::detail::host_send_ipv4(r.endpoint, r_config, 0, packet, send_actions);
    REQUIRE(send_actions.frames.size() == 1);
    CHECK(send_actions.frames[0].interface_index == 0);
    const Result<netsim::EthernetFrame> frame =
        netsim::parse_ethernet_frame(send_actions.frames[0].frame);
    REQUIRE(frame);
    CHECK(frame.value().header.destination == MacA);
}

TEST_CASE("A router takes no commands", "[router]") {
    Simulation sim = start(host_and_router());
    netsim::StartPing ping;
    ping.device = DeviceId{2};
    ping.destination = IpA;
    const Result<void> scheduled = netsim::schedule_command(sim, 0, ping);
    REQUIRE_FALSE(scheduled);
    CHECK(scheduled.error().message.find("router") != std::string::npos);
}
