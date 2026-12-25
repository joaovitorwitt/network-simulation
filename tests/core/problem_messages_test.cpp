// The texts of validate()'s problems (network_config.hpp). Each one must say what
// is wrong, on which device, and what to do about it, so a student can fix the
// network without other help. One case per kind of problem, each with the exact
// text, so a rewording shows up in a review.

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::InterfaceConfig;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkEndpoint;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::NetworkConfig;
using netsim::Problem;
using netsim::ProblemKind;
using netsim::RouteConfig;
using netsim::validate;

namespace {

constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = make_ipv4_address(192, 0, 2, 2);
constexpr Ipv4Address IpC = make_ipv4_address(198, 51, 100, 1);
constexpr Ipv4Address IpR0 = make_ipv4_address(192, 0, 2, 254);
constexpr Ipv4Address IpR1 = make_ipv4_address(198, 51, 100, 254);

MacAddress mac(std::uint32_t device, std::uint32_t index) {
    return MacAddress{
        {
            0x00,
            0x00,
            0x5E,
            0x00,
            static_cast<std::uint8_t>(device),
            static_cast<std::uint8_t>(index),
        },
    };
}

InterfaceConfig interface(std::uint32_t device, std::uint32_t index,
                          std::optional<Ipv4Prefix> ipv4) {
    InterfaceConfig result;
    result.name = "eth" + std::to_string(index);
    result.mac = mac(device, index);
    result.ipv4 = ipv4;
    return result;
}

DeviceConfig host(std::uint32_t id, std::string name, Ipv4Address ip) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.name = std::move(name);
    device.interfaces.push_back(interface(id, 0, Ipv4Prefix{ip, 24}));
    return device;
}

DeviceConfig ethernet_switch(std::uint32_t id, std::string name) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Switch;
    device.name = std::move(name);
    for (std::uint32_t port = 0; port < 4; ++port) {
        device.interfaces.push_back(interface(id, port, std::nullopt));
    }
    return device;
}

DeviceConfig router(std::uint32_t id) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Router;
    device.name = "r";
    device.interfaces.push_back(interface(id, 0, Ipv4Prefix{IpR0, 24}));
    device.interfaces.push_back(interface(id, 1, Ipv4Prefix{IpR1, 24}));
    return device;
}

LinkEndpoint end(std::uint32_t device, std::uint32_t index = 0) {
    return LinkEndpoint{DeviceId{device}, index};
}

LinkConfig cable(std::uint32_t id, LinkEndpoint a, LinkEndpoint b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = a;
    link.b = b;
    return link;
}

// A (1) and B (2) on a switch (3) with the router (4), whose other side is a
// cable to C (5). A problem-free network: each case below breaks one thing.
NetworkConfig scenario() {
    NetworkConfig config;
    config.devices = {
        host(1, "a", IpA), host(2, "b", IpB), ethernet_switch(3, "sw"),
        router(4),         host(5, "c", IpC),
    };
    config.devices[0].default_gateway = IpR0;
    config.devices[1].default_gateway = IpR0;
    config.devices[4].default_gateway = IpR1;
    config.links = {
        cable(1, end(1), end(3, 0)),
        cable(2, end(2), end(3, 1)),
        cable(3, end(4, 0), end(3, 2)),
        cable(4, end(4, 1), end(5)),
    };
    return config;
}

RouteConfig route(Ipv4Prefix destination, Ipv4Address next_hop) {
    return RouteConfig{.destination = destination, .next_hop = next_hop};
}

constexpr Ipv4Address Elsewhere = make_ipv4_address(203, 0, 113, 0);

// The text of the first problem of this kind, or "(none)".
std::string text_of(const NetworkConfig& config, ProblemKind kind) {
    for (const Problem& problem : validate(config)) {
        if (problem.kind == kind) {
            return problem.message;
        }
    }
    return "(none)";
}

void check(const NetworkConfig& config, ProblemKind kind, const std::string& expected) {
    const std::string actual = text_of(config, kind);
    INFO(actual);
    CHECK(actual == expected);
}

std::string_view host_address() {
    return "type an address such as 192.0.2.10/24";
}

} // namespace

TEST_CASE("the problems of devices say what to change", "[network_config][messages]") {
    NetworkConfig config = scenario();
    SECTION("a repeated id") {
        config.devices[1].id = DeviceId{1};
        check(config, ProblemKind::DuplicateDeviceId,
              "\"b\": another device already has the id 1; give each device its own id in the "
              "file");
    }
    SECTION("an empty name") {
        config.devices[0].name = "";
        check(config, ProblemKind::EmptyDeviceName,
              "a device (id 1) has no name: select it and type a name");
    }
    SECTION("a repeated name") {
        config.devices[1].name = "a";
        check(config, ProblemKind::RepeatedDeviceName,
              "\"a\": another device (id 1) has the same name; rename one of them so that they "
              "can be told apart");
    }
    SECTION("a zero MAC address") {
        config.devices[0].interfaces[0].mac = MacAddress{};
        check(config, ProblemKind::ZeroMacAddress,
              "\"a\" eth0: the MAC address is all zeros; give it a unique address such as "
              "02:00:00:00:00:01");
    }
    SECTION("a multicast MAC address") {
        config.devices[0].interfaces[0].mac = MacAddress{{0x01, 0x00, 0x5E, 0x00, 0x00, 0x01}};
        check(config, ProblemKind::MulticastMacAddress,
              "\"a\" eth0: the MAC address is a multicast (group) address; the lowest bit of its "
              "first byte must be 0, as in 02:00:00:00:00:01");
    }
    SECTION("a repeated MAC address") {
        config.devices[1].interfaces[0].mac = config.devices[0].interfaces[0].mac;
        check(config, ProblemKind::DuplicateMacAddress,
              "\"b\" eth0: \"a\" eth0 has the same MAC address; change one of them, or switches "
              "and ARP will confuse the two");
    }
}

TEST_CASE("the problems of addresses say what to type", "[network_config][messages]") {
    NetworkConfig config = scenario();
    std::optional<Ipv4Prefix>& address = config.devices[0].interfaces[0].ipv4;
    SECTION("a prefix longer than 32") {
        address = Ipv4Prefix{IpA, 33};
        check(config, ProblemKind::Ipv4PrefixTooLong,
              "\"a\" eth0: 192.0.2.1/33: the prefix length is more than 32; use a length from 0 "
              "to 32, such as /24");
    }
    SECTION("0.0.0.0") {
        address = Ipv4Prefix{Ipv4Address{}, 24};
        check(config, ProblemKind::Ipv4ZeroAddress,
              R"("a" eth0: 0.0.0.0/24: 0.0.0.0 means "this host" and cannot be assigned; )" +
                  std::string{host_address()});
    }
    SECTION("loopback") {
        address = Ipv4Prefix{make_ipv4_address(127, 0, 0, 1), 8};
        check(config, ProblemKind::Ipv4LoopbackAddress,
              "\"a\" eth0: 127.0.0.1/8: the address is in the loopback block 127.0.0.0/8, which "
              "never leaves a host; " +
                  std::string{host_address()});
    }
    SECTION("multicast") {
        address = Ipv4Prefix{make_ipv4_address(224, 0, 0, 5), 24};
        check(config, ProblemKind::Ipv4MulticastAddress,
              "\"a\" eth0: 224.0.0.5/24: the address is a multicast address (224.0.0.0/4), which "
              "names a group, not one interface; " +
                  std::string{host_address()});
    }
    SECTION("reserved") {
        address = Ipv4Prefix{make_ipv4_address(240, 0, 0, 1), 24};
        check(config, ProblemKind::Ipv4ReservedAddress,
              "\"a\" eth0: 240.0.0.1/24: the address is in the reserved block 240.0.0.0/4; " +
                  std::string{host_address()});
    }
    SECTION("the network address") {
        address = Ipv4Prefix{make_ipv4_address(192, 0, 2, 0), 24};
        check(config, ProblemKind::Ipv4NetworkAddress,
              "\"a\" eth0: 192.0.2.0/24: the address is the subnet's network address (its first "
              "one); use another address of the subnet");
    }
    SECTION("the broadcast address") {
        address = Ipv4Prefix{make_ipv4_address(192, 0, 2, 255), 24};
        check(config, ProblemKind::Ipv4BroadcastAddress,
              "\"a\" eth0: 192.0.2.255/24: the address is the subnet's broadcast address (its "
              "last one); use another address of the subnet");
    }
    SECTION("a repeated address") {
        config.devices[1].interfaces[0].ipv4 = Ipv4Prefix{IpA, 24};
        check(config, ProblemKind::DuplicateIpv4Address,
              "\"b\" eth0: \"a\" eth0 has the same IPv4 address 192.0.2.1; give each interface "
              "its own address");
    }
    SECTION("a gateway off the subnet") {
        config.devices[0].default_gateway = make_ipv4_address(203, 0, 113, 1);
        check(config, ProblemKind::GatewayOutsideSubnet,
              "\"a\": the default gateway 203.0.113.1 is not on the subnet of any of its "
              "interfaces; a gateway must be a neighbor, so use an address of the host's own "
              "subnet, or change the host's address");
    }
}

TEST_CASE("the problems of switches and routers say what to remove or add",
          "[network_config][messages]") {
    NetworkConfig config = scenario();
    DeviceConfig& sw = config.devices[2];
    DeviceConfig& r = config.devices[3];
    SECTION("an address on a switch port") {
        sw.interfaces[3].ipv4 = Ipv4Prefix{IpA, 24};
        check(config, ProblemKind::SwitchIpv4Address,
              "\"sw\" eth3: a switch port has no IPv4 address; clear it (a switch works below "
              "IP)");
    }
    SECTION("a gateway on a switch") {
        sw.default_gateway = IpA;
        check(config, ProblemKind::SwitchDefaultGateway,
              "\"sw\": a switch has no default gateway; clear it (a switch works below IP)");
    }
    SECTION("a router interface without an address") {
        r.interfaces[1].ipv4 = std::nullopt;
        check(config, ProblemKind::RouterInterfaceWithoutIpv4,
              "\"r\" eth1: a router interface without an IPv4 address cannot route; select the "
              "router and type an address for it");
    }
    SECTION("overlapping router subnets") {
        r.interfaces[1].ipv4 = Ipv4Prefix{make_ipv4_address(192, 0, 2, 200), 24};
        check(config, ProblemKind::OverlappingRouterSubnets,
              "\"r\" eth1: 192.0.2.200/24 overlaps \"r\" eth0 192.0.2.254/24: a packet for an "
              "address in both subnets could leave by either interface, and the routing table "
              "cannot say which one is meant; give the two interfaces subnets that do not "
              "overlap, such as 192.0.2.0/24 and 198.51.100.0/24");
    }
    SECTION("a gateway on a router") {
        r.default_gateway = IpA;
        check(config, ProblemKind::RouterDefaultGateway,
              "\"r\": a router has no default gateway; clear it and add a route to 0.0.0.0/0 "
              "instead");
    }
}

TEST_CASE("the problems of routes say how to write them", "[network_config][messages]") {
    NetworkConfig config = scenario();
    std::vector<RouteConfig>& routes = config.devices[3].routes;
    const Ipv4Prefix far{Elsewhere, 24};
    SECTION("routes on a host") {
        config.devices[0].routes = {route(far, IpR0)};
        check(config, ProblemKind::RoutesNotOnRouter,
              "\"a\": a host has no static routes; remove them and use a default gateway");
    }
    SECTION("routes on a switch") {
        config.devices[2].routes = {route(far, IpR0)};
        check(config, ProblemKind::RoutesNotOnRouter,
              "\"sw\": a switch has no static routes; remove them");
    }
    SECTION("a destination with host bits") {
        routes = {route(Ipv4Prefix{make_ipv4_address(203, 0, 113, 5), 24}, IpC)};
        check(config, ProblemKind::RoutePrefixHostBits,
              "\"r\" route 0 (203.0.113.5/24 via 198.51.100.1): the destination has host bits "
              "set; the subnet is 203.0.113.0/24; type that instead");
    }
    SECTION("a repeated destination") {
        routes = {route(far, IpC), route(far, IpC)};
        check(config, ProblemKind::DuplicateRoutePrefix,
              "\"r\" route 1 (203.0.113.0/24 via 198.51.100.1): route 0 already has the "
              "destination 203.0.113.0/24; remove one of the two or change its destination");
    }
    SECTION("a next hop off every subnet") {
        routes = {route(far, make_ipv4_address(10, 9, 9, 9))};
        check(config, ProblemKind::RouteNextHopNotConnected,
              "\"r\" route 0 (203.0.113.0/24 via 10.9.9.9): the next hop is not on the subnet of "
              "any of its interfaces; the next hop must be a neighbor, so give an interface an "
              "address in its subnet, or change the next hop");
    }
    SECTION("a next hop that is the router itself") {
        routes = {route(far, IpR0)};
        check(config, ProblemKind::RouteNextHopNotConnected,
              "\"r\" route 0 (203.0.113.0/24 via 192.0.2.254): the next hop is one of the "
              "router's own addresses; use the address of the neighbor router");
    }
}

TEST_CASE("the warnings about neighbors say what to change", "[network_config][messages]") {
    NetworkConfig config = scenario();
    SECTION("an interface on another subnet") {
        config.devices[0].interfaces[0].ipv4 = Ipv4Prefix{IpA, 25};
        check(config, ProblemKind::SubnetMismatch,
              "\"b\" eth0: 192.0.2.2/24 and \"a\" eth0 192.0.2.1/25 are on one network but on "
              "different subnets: some packets between them will go to the gateway, or nowhere; "
              "give them addresses of one subnet");
    }
    SECTION("overlapping subnets on two networks") {
        config.devices[4].interfaces[0].ipv4 = Ipv4Prefix{make_ipv4_address(192, 0, 2, 50), 24};
        check(config, ProblemKind::OverlappingSubnets,
              "\"c\" eth0: 192.0.2.50/24 and \"a\" eth0 192.0.2.1/24 overlap but are on "
              "different networks: packets for one cannot reach the other; give each network "
              "its own subnet");
    }
    SECTION("a gateway nobody has") {
        config.devices[0].default_gateway = make_ipv4_address(192, 0, 2, 99);
        check(config, ProblemKind::GatewayNotFound,
              "\"a\": the default gateway 192.0.2.99: nothing on that network has this address; "
              "give a router that address, or change it to the address of one");
    }
    SECTION("a gateway that is a host") {
        config.devices[0].default_gateway = IpB;
        check(config, ProblemKind::GatewayNotRouter,
              "\"a\": the default gateway 192.0.2.2: the address belongs to \"b\" eth0, and a "
              "host does not forward packets; use the address of a router");
    }
    SECTION("a next hop nobody has") {
        config.devices[3].routes = {route(Ipv4Prefix{Elsewhere, 24}, IpC)};
        config.devices[4].interfaces[0].ipv4 = Ipv4Prefix{make_ipv4_address(198, 51, 100, 2), 24};
        check(config, ProblemKind::NextHopNotFound,
              "\"r\" route 0 (203.0.113.0/24 via 198.51.100.1): nothing on that network has this "
              "address; give a router that address, or change it to the address of one");
    }
    SECTION("a next hop that is a host") {
        config.devices[3].routes = {route(Ipv4Prefix{Elsewhere, 24}, IpC)};
        check(config, ProblemKind::NextHopNotRouter,
              "\"r\" route 0 (203.0.113.0/24 via 198.51.100.1): the address belongs to \"c\" "
              "eth0, and a host does not forward packets; use the address of a router");
    }
}

TEST_CASE("the problems of cables say which cable and what to do", "[network_config][messages]") {
    NetworkConfig config = scenario();
    SECTION("a repeated id") {
        config.links[1].id = LinkId{1};
        check(config, ProblemKind::DuplicateLinkId,
              "the cable between \"b\" and \"sw\": another link already has the id 1; give each "
              "link its own id in the file");
    }
    SECTION("an end on a device that is not there") {
        config.links[3].b.device = DeviceId{9};
        check(config, ProblemKind::MissingDevice,
              "link 4, end b: there is no device 9; connect the cable to a device that exists");
    }
    SECTION("an end on an interface that is not there") {
        config.links[0].a.interface_index = 5;
        check(config, ProblemKind::MissingInterface,
              "the cable between \"a\" and \"sw\", end a: \"a\" has no interface 5 (it has 1); "
              "connect the cable to one of them");
    }
    SECTION("both ends on one device") {
        config.links.push_back(cable(5, end(3, 3), end(3, 3)));
        check(config, ProblemKind::LinkToSameDevice,
              "the cable between \"sw\" and \"sw\": both ends are on \"sw\"; connect the cable "
              "to two different devices");
    }
    SECTION("an interface with two cables") {
        config.links.push_back(cable(5, end(1), end(3, 3)));
        check(config, ProblemKind::InterfaceAlreadyLinked,
              "the cable between \"a\" and \"sw\": \"a\" eth0 is already used by another cable; "
              "an interface takes one cable, so remove one of the two");
    }
    SECTION("a loop of switches") {
        NetworkConfig loop;
        loop.devices = {ethernet_switch(1, "sw1"), ethernet_switch(2, "sw2")};
        loop.links = {cable(1, end(1, 0), end(2, 0)), cable(2, end(1, 1), end(2, 1))};
        check(loop, ProblemKind::SwitchLoop,
              "\"sw1\" and \"sw2\" form a loop: without STP, a broadcast frame will circle forever "
              "(broadcast storm); remove one of the cables of the loop");
    }
}
