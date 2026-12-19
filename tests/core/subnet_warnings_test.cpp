// Broadcast domains and the warnings that compare the devices of a network
// (network_config.hpp). Addresses and MAC addresses are the ones RFC 5737 and
// RFC 9542 reserve for documentation.

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using netsim::broadcast_domains;
using netsim::BroadcastDomain;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::has_errors;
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
using netsim::Severity;
using netsim::validate;

namespace {

constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = make_ipv4_address(192, 0, 2, 2);
constexpr Ipv4Address IpC = make_ipv4_address(198, 51, 100, 1);
constexpr Ipv4Address IpR0 = make_ipv4_address(192, 0, 2, 254);
constexpr Ipv4Address IpR1 = make_ipv4_address(198, 51, 100, 254);
constexpr Ipv4Address Nobody = make_ipv4_address(192, 0, 2, 99);

// A different MAC address for each interface of each device.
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

DeviceConfig host(std::uint32_t id, std::string name, Ipv4Address ip, std::uint8_t length = 24) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.name = std::move(name);
    device.interfaces.push_back(interface(id, 0, Ipv4Prefix{ip, length}));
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

DeviceConfig router(std::uint32_t id, Ipv4Address eth0 = IpR0, Ipv4Address eth1 = IpR1) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Router;
    device.name = "r";
    device.interfaces.push_back(interface(id, 0, Ipv4Prefix{eth0, 24}));
    device.interfaces.push_back(interface(id, 1, Ipv4Prefix{eth1, 24}));
    return device;
}

LinkConfig cable(std::uint32_t id, LinkEndpoint a, LinkEndpoint b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = a;
    link.b = b;
    return link;
}

LinkEndpoint end(std::uint32_t device, std::uint32_t index = 0) {
    return LinkEndpoint{DeviceId{device}, index};
}

NetworkConfig two_hosts(DeviceConfig a, DeviceConfig b) {
    NetworkConfig config;
    config.devices = {std::move(a), std::move(b)};
    config.links = {cable(1, end(1), end(2))};
    return config;
}

// The version 1 scenario: A (1) and B (2) on a switch (3) with the router (4),
// whose other side is a cable to C (5). Every host has its gateway.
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

// Exactly one problem, a warning about this device, whose message has `text`.
void require_warning(const NetworkConfig& config, ProblemKind kind, std::uint32_t device,
                     const std::string& text) {
    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 1);
    INFO(problems[0].message);
    CHECK(problems[0].kind == kind);
    CHECK(problems[0].severity == Severity::Warning);
    CHECK(problems[0].device == DeviceId{device});
    CHECK(problems[0].message.find(text) != std::string::npos);
    CHECK(!has_errors(problems));
}

} // namespace

TEST_CASE("broadcast_domains: two hosts on a cable are one domain") {
    const std::vector<BroadcastDomain> domains =
        broadcast_domains(two_hosts(host(1, "a", IpA), host(2, "b", IpB)));
    REQUIRE(domains.size() == 1);
    CHECK(domains[0] == BroadcastDomain{end(1), end(2)});
}

TEST_CASE("broadcast_domains: switches join all their ports") {
    NetworkConfig config;
    config.devices = {
        host(1, "a", IpA), ethernet_switch(2, "sw1"), ethernet_switch(3, "sw2"),
        host(4, "b", IpB), host(5, "c", IpC),
    };
    config.links = {
        cable(1, end(1), end(2, 0)),
        cable(2, end(2, 3), end(3, 3)),
        cable(3, end(3, 0), end(4)),
        cable(4, end(3, 1), end(5)),
    };
    const std::vector<BroadcastDomain> domains = broadcast_domains(config);
    REQUIRE(domains.size() == 1);
    CHECK(domains[0] == BroadcastDomain{end(1), end(2, 0), end(2, 1), end(2, 2), end(2, 3),
                                        end(3, 0), end(3, 1), end(3, 2), end(3, 3), end(4),
                                        end(5)});
}

TEST_CASE("broadcast_domains: a router is in both domains of the version 1 scenario") {
    const std::vector<BroadcastDomain> domains = broadcast_domains(scenario());
    REQUIRE(domains.size() == 2);
    CHECK(domains[0] ==
          BroadcastDomain{end(1), end(2), end(3, 0), end(3, 1), end(3, 2), end(3, 3), end(4, 0)});
    CHECK(domains[1] == BroadcastDomain{end(4, 1), end(5)});
}

TEST_CASE("broadcast_domains: an interface with no cable is alone") {
    NetworkConfig config;
    config.devices = {router(1), host(2, "a", IpA)};
    // A link with an error joins nothing.
    config.links = {cable(1, end(1, 7), end(2))};
    const std::vector<BroadcastDomain> domains = broadcast_domains(config);
    REQUIRE(domains.size() == 3);
    CHECK(domains[0] == BroadcastDomain{end(1, 0)});
    CHECK(domains[1] == BroadcastDomain{end(1, 1)});
    CHECK(domains[2] == BroadcastDomain{end(2)});
}

TEST_CASE("the version 1 scenario has no warnings, with or without a host's gateway") {
    NetworkConfig config = scenario();
    CHECK(validate(config).empty());
    // Forgetting it is the lesson of the scenario: found in the capture.
    config.devices[0].default_gateway.reset();
    CHECK(validate(config).empty());
}

TEST_CASE("two interfaces of one network on different subnets are warned about") {
    require_warning(two_hosts(host(1, "a", IpA), host(2, "b", IpB, 16)),
                    ProblemKind::SubnetMismatch, 2,
                    "device 2 \"b\" interface 0 \"eth0\": 192.0.2.2/16 and device 1 \"a\" "
                    "interface 0 \"eth0\" 192.0.2.1/24 are on one network");
    require_warning(two_hosts(host(1, "a", IpA), host(2, "c", IpC)), ProblemKind::SubnetMismatch, 2,
                    "different subnets");
}

TEST_CASE("overlapping subnets on different networks are warned about") {
    NetworkConfig config;
    config.devices = {host(1, "a", IpA), host(2, "b", IpB), host(3, "c", IpA), host(4, "d", IpB)};
    config.devices[2].interfaces[0].ipv4 = Ipv4Prefix{make_ipv4_address(192, 0, 2, 3), 24};
    config.devices[3].interfaces[0].ipv4 = Ipv4Prefix{make_ipv4_address(192, 0, 2, 4), 24};
    config.links = {cable(1, end(1), end(2)), cable(2, end(3), end(4))};

    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].kind == ProblemKind::OverlappingSubnets);
    CHECK(problems[0].device == DeviceId{3});
    CHECK(problems[1].kind == ProblemKind::OverlappingSubnets);
    CHECK(problems[1].device == DeviceId{4});
    CHECK(problems[0].message.find("different networks") != std::string::npos);
    CHECK(!has_errors(problems));

    // Without the second cable, those hosts are not checked.
    config.links.pop_back();
    CHECK(validate(config).empty());
}

TEST_CASE("a gateway no interface of the network has is warned about") {
    NetworkConfig config = scenario();
    config.devices[0].default_gateway = Nobody;
    require_warning(config, ProblemKind::GatewayNotFound, 1,
                    "device 1 \"a\": the default gateway 192.0.2.99: nothing on that network has "
                    "this address");
}

TEST_CASE("a gateway that is a host is warned about") {
    NetworkConfig config = scenario();
    config.devices[0].default_gateway = IpB;
    require_warning(config, ProblemKind::GatewayNotRouter, 1,
                    R"(belongs to device 2 "b" interface 0 "eth0", and a host does not forward)");
}

TEST_CASE("a next hop no interface of the network has is warned about") {
    NetworkConfig config = scenario();
    config.devices[3].routes.push_back(
        RouteConfig{Ipv4Prefix{make_ipv4_address(203, 0, 113, 0), 24}, Nobody});
    require_warning(config, ProblemKind::NextHopNotFound, 4,
                    "device 4 \"r\" route 0 (203.0.113.0/24 via 192.0.2.99): nothing");
}

TEST_CASE("a next hop that is a host is warned about") {
    NetworkConfig config = scenario();
    config.devices[3].routes.push_back(
        RouteConfig{Ipv4Prefix{make_ipv4_address(203, 0, 113, 0), 24}, IpA});
    require_warning(config, ProblemKind::NextHopNotRouter, 4, "belongs to device 1 \"a\"");
}
