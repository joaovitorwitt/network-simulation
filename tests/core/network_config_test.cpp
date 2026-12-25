#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::has_errors;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::LinkSpeed;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::NetworkConfig;
using netsim::Problem;
using netsim::ProblemKind;
using netsim::Severity;
using netsim::validate;

namespace {

// RFC 9542 reserves 00-00-5E-00-53-00 to -FF for documentation.
constexpr MacAddress doc_mac(std::uint8_t last) {
    return MacAddress{{0x00, 0x00, 0x5E, 0x00, 0x53, last}};
}

DeviceConfig host(std::uint32_t id, std::string name, std::uint8_t mac_last_byte) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Host;
    device.name = std::move(name);
    device.interfaces.push_back({"eth0", doc_mac(mac_last_byte), std::nullopt});
    return device;
}

LinkConfig cable(std::uint32_t id, std::uint32_t device_a, std::uint32_t device_b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = {DeviceId{device_a}, 0};
    link.b = {DeviceId{device_b}, 0};
    return link;
}

// pc1 (id 1) and pc2 (id 2) joined by link 1: a network with no problem.
NetworkConfig two_hosts() {
    NetworkConfig config;
    config.devices.push_back(host(1, "pc1", 0x01));
    config.devices.push_back(host(2, "pc2", 0x02));
    config.links.push_back(cable(1, 1, 2));
    return config;
}

// Checks that there is exactly one problem, of this kind, about this device.
void require_one_device_problem(const std::vector<Problem>& problems, ProblemKind kind,
                                std::uint32_t device, Severity severity = Severity::Error) {
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == kind);
    CHECK(problems[0].severity == severity);
    CHECK(problems[0].device == DeviceId{device});
    CHECK_FALSE(problems[0].link.has_value());
    CHECK_FALSE(problems[0].message.empty());
}

void require_one_link_problem(const std::vector<Problem>& problems, ProblemKind kind,
                              std::uint32_t link) {
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == kind);
    CHECK(problems[0].severity == Severity::Error);
    CHECK(problems[0].link == LinkId{link});
    CHECK_FALSE(problems[0].device.has_value());
    CHECK_FALSE(problems[0].message.empty());
}

} // namespace

TEST_CASE("A new link has the documented defaults", "[network_config]") {
    const LinkConfig link;
    CHECK(link.speed == LinkSpeed::Mbps1000);
    CHECK(link.propagation_delay == 500);
    CHECK(link.queue_capacity == 100);
}

TEST_CASE("Two connected hosts have no problem", "[network_config]") {
    const std::vector<Problem> problems = validate(two_hosts());
    CHECK(problems.empty());
    CHECK_FALSE(has_errors(problems));
}

TEST_CASE("An empty network has no problem", "[network_config]") {
    CHECK(validate(NetworkConfig{}).empty());
}

TEST_CASE("A repeated device id is an error on the later device", "[network_config]") {
    NetworkConfig config;
    config.devices.push_back(host(1, "pc1", 0x01));
    config.devices.push_back(host(1, "pc2", 0x02));
    const std::vector<Problem> problems = validate(config);
    require_one_device_problem(problems, ProblemKind::DuplicateDeviceId, 1);
    CHECK(problems[0].message.find("pc2") != std::string::npos);
}

TEST_CASE("A repeated link id is an error", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices.push_back(host(3, "pc3", 0x03));
    config.devices.push_back(host(4, "pc4", 0x04));
    config.links.push_back(cable(1, 3, 4));
    require_one_link_problem(validate(config), ProblemKind::DuplicateLinkId, 1);
}

TEST_CASE("A link to a missing device is an error", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.links[0].b.device = DeviceId{9};
    require_one_link_problem(validate(config), ProblemKind::MissingDevice, 1);
}

TEST_CASE("A link to a missing interface is an error", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.links[0].a.interface_index = 1; // pc1 has only interface 0
    require_one_link_problem(validate(config), ProblemKind::MissingInterface, 1);
}

TEST_CASE("An interface used by two links is an error on the later link", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices.push_back(host(3, "pc3", 0x03));
    config.links.push_back(cable(2, 3, 1)); // pc1's eth0 is already on link 1
    const std::vector<Problem> problems = validate(config);
    require_one_link_problem(problems, ProblemKind::InterfaceAlreadyLinked, 2);
    CHECK(problems[0].message.find("another cable") != std::string::npos);
}

TEST_CASE("A link with both ends on one device is an error", "[network_config]") {
    NetworkConfig config;
    DeviceConfig pc = host(1, "pc1", 0x01);
    pc.interfaces.push_back({"eth1", doc_mac(0x02), std::nullopt});
    config.devices.push_back(pc);
    LinkConfig loop = cable(1, 1, 1);
    loop.b.interface_index = 1;
    config.links.push_back(loop);
    require_one_link_problem(validate(config), ProblemKind::LinkToSameDevice, 1);
}

TEST_CASE("A MAC address used twice is an error on the later interface", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices[1].interfaces[0].mac = doc_mac(0x01); // pc1's address
    require_one_device_problem(validate(config), ProblemKind::DuplicateMacAddress, 2);
}

TEST_CASE("A MAC address of all zeros is an error", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices[0].interfaces[0].mac = MacAddress{};
    require_one_device_problem(validate(config), ProblemKind::ZeroMacAddress, 1);
}

TEST_CASE("A multicast MAC address is an error", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices[1].interfaces[0].mac = MacAddress{{0x01, 0x00, 0x5E, 0x00, 0x00, 0x01}};
    require_one_device_problem(validate(config), ProblemKind::MulticastMacAddress, 2);

    config.devices[1].interfaces[0].mac = netsim::BroadcastMac;
    require_one_device_problem(validate(config), ProblemKind::MulticastMacAddress, 2);
}

TEST_CASE("An empty device name is an error", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices[0].name.clear();
    require_one_device_problem(validate(config), ProblemKind::EmptyDeviceName, 1);
}

TEST_CASE("A repeated device name is only a warning", "[network_config]") {
    NetworkConfig config = two_hosts();
    config.devices[1].name = "pc1";
    const std::vector<Problem> problems = validate(config);
    require_one_device_problem(problems, ProblemKind::RepeatedDeviceName, 2, Severity::Warning);
    CHECK_FALSE(has_errors(problems));
}

TEST_CASE("Problems come out devices first, then links, in list order", "[network_config]") {
    // The mistakes are made in a different order from the one expected, so the
    // result cannot just follow the order the test made them in.
    NetworkConfig config = two_hosts();
    config.links[0].b.device = DeviceId{9};
    config.devices.push_back(host(3, "", 0x03));
    config.devices[0].interfaces[0].mac = MacAddress{};

    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 3);
    CHECK(problems[0].kind == ProblemKind::ZeroMacAddress);
    CHECK(problems[0].device == DeviceId{1});
    CHECK(problems[1].kind == ProblemKind::EmptyDeviceName);
    CHECK(problems[1].device == DeviceId{3});
    CHECK(problems[2].kind == ProblemKind::MissingDevice);
    CHECK(problems[2].link == LinkId{1});
    CHECK(has_errors(problems));
}

// --- IPv4 settings --------------------------------------------------------------

namespace {

// RFC 5737 reserves 192.0.2.0/24 for documentation.
constexpr netsim::Ipv4Address doc_ip(std::uint8_t last) {
    return netsim::make_ipv4_address(192, 0, 2, last);
}

// two_hosts() with 192.0.2.1/24 and 192.0.2.2/24.
NetworkConfig two_hosts_with_ipv4() {
    NetworkConfig config = two_hosts();
    config.devices[0].interfaces[0].ipv4 = Ipv4Prefix{doc_ip(1), 24};
    config.devices[1].interfaces[0].ipv4 = Ipv4Prefix{doc_ip(2), 24};
    return config;
}

// The problem pc2's address gets, set to `prefix`.
std::vector<Problem> problems_with_address(Ipv4Prefix prefix) {
    NetworkConfig config = two_hosts_with_ipv4();
    config.devices[1].interfaces[0].ipv4 = prefix;
    return validate(config);
}

} // namespace

TEST_CASE("Hosts with IPv4 addresses, or without, have no problem", "[network_config]") {
    CHECK(validate(two_hosts_with_ipv4()).empty());

    NetworkConfig config = two_hosts_with_ipv4();
    config.devices[0].interfaces[0].ipv4.reset();
    config.devices[1].default_gateway = doc_ip(254);
    // No cable: on one, nothing having the gateway's address would be a warning.
    config.links.clear();
    CHECK(validate(config).empty());
}

TEST_CASE("A prefix longer than 32 is an error", "[network_config]") {
    require_one_device_problem(problems_with_address({doc_ip(2), 33}),
                               ProblemKind::Ipv4PrefixTooLong, 2);
}

TEST_CASE("An interface address of 0.0.0.0 is an error", "[network_config]") {
    require_one_device_problem(problems_with_address({Ipv4Address{}, 8}),
                               ProblemKind::Ipv4ZeroAddress, 2);
}

TEST_CASE("A loopback interface address is an error", "[network_config]") {
    require_one_device_problem(problems_with_address({make_ipv4_address(127, 0, 0, 1), 8}),
                               ProblemKind::Ipv4LoopbackAddress, 2);
}

TEST_CASE("A multicast interface address is an error", "[network_config]") {
    require_one_device_problem(problems_with_address({make_ipv4_address(224, 0, 0, 251), 24}),
                               ProblemKind::Ipv4MulticastAddress, 2);
    require_one_device_problem(problems_with_address({make_ipv4_address(239, 1, 2, 3), 24}),
                               ProblemKind::Ipv4MulticastAddress, 2);
}

TEST_CASE("A reserved interface address is an error", "[network_config]") {
    require_one_device_problem(problems_with_address({make_ipv4_address(240, 0, 0, 1), 24}),
                               ProblemKind::Ipv4ReservedAddress, 2);
    require_one_device_problem(problems_with_address({make_ipv4_address(255, 255, 255, 255), 32}),
                               ProblemKind::Ipv4ReservedAddress, 2);
}

TEST_CASE("A subnet's network address is an error on an interface", "[network_config]") {
    require_one_device_problem(problems_with_address({doc_ip(0), 24}),
                               ProblemKind::Ipv4NetworkAddress, 2);
    require_one_device_problem(problems_with_address({doc_ip(4), 30}),
                               ProblemKind::Ipv4NetworkAddress, 2);
}

TEST_CASE("A subnet's broadcast address is an error on an interface", "[network_config]") {
    require_one_device_problem(problems_with_address({doc_ip(255), 24}),
                               ProblemKind::Ipv4BroadcastAddress, 2);
    require_one_device_problem(problems_with_address({doc_ip(7), 30}),
                               ProblemKind::Ipv4BroadcastAddress, 2);
}

TEST_CASE("On a /31 or /32 every address is a host address", "[network_config]") {
    // RFC 3021: a point-to-point link needs only two addresses, so a /31 uses
    // both. A /32 is a single address.
    NetworkConfig config = two_hosts_with_ipv4();
    config.devices[0].interfaces[0].ipv4 = Ipv4Prefix{doc_ip(0), 31};
    config.devices[1].interfaces[0].ipv4 = Ipv4Prefix{doc_ip(1), 31};
    CHECK(validate(config).empty());

    // No cable: on one, a /32 next to a /31 would be a SubnetMismatch.
    config.links.clear();
    config.devices[1].interfaces[0].ipv4 = Ipv4Prefix{doc_ip(255), 32};
    CHECK(validate(config).empty());
}

TEST_CASE("An IPv4 address used twice is a warning on the later interface", "[network_config]") {
    // A different prefix length does not make it a different address.
    // No cable, which would add the warning about the different subnets.
    NetworkConfig config = two_hosts_with_ipv4();
    config.links.clear();
    config.devices[1].interfaces[0].ipv4 = Ipv4Prefix{doc_ip(1), 25};
    const std::vector<Problem> problems = validate(config);
    require_one_device_problem(problems, ProblemKind::DuplicateIpv4Address, 2, Severity::Warning);
    CHECK_FALSE(has_errors(problems));
}

TEST_CASE("A gateway outside every subnet of the device is a warning", "[network_config]") {
    NetworkConfig config = two_hosts_with_ipv4();
    config.devices[0].default_gateway = make_ipv4_address(198, 51, 100, 1);
    const std::vector<Problem> problems = validate(config);
    require_one_device_problem(problems, ProblemKind::GatewayOutsideSubnet, 1, Severity::Warning);
    CHECK_FALSE(has_errors(problems));

    // Without any address, no subnet contains the gateway.
    config.devices[0].default_gateway = doc_ip(254);
    config.devices[0].interfaces[0].ipv4.reset();
    require_one_device_problem(validate(config), ProblemKind::GatewayOutsideSubnet, 1,
                               Severity::Warning);
}

TEST_CASE("Within a device, addresses come after MAC addresses, then the gateway",
          "[network_config]") {
    NetworkConfig config = two_hosts_with_ipv4();
    DeviceConfig& pc1 = config.devices[0];
    pc1.default_gateway = make_ipv4_address(198, 51, 100, 1);
    pc1.interfaces[0].ipv4 = Ipv4Prefix{make_ipv4_address(127, 0, 0, 1), 8};
    pc1.interfaces[0].mac = MacAddress{};

    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 3);
    CHECK(problems[0].kind == ProblemKind::ZeroMacAddress);
    CHECK(problems[1].kind == ProblemKind::Ipv4LoopbackAddress);
    CHECK(problems[2].kind == ProblemKind::GatewayOutsideSubnet);
}

// --- Switches -------------------------------------------------------------------

namespace {

// A switch (id 3) with two ports, joined to pc1 and pc2.
NetworkConfig two_hosts_on_a_switch() {
    NetworkConfig config;
    config.devices.push_back(host(1, "pc1", 0x01));
    config.devices.push_back(host(2, "pc2", 0x02));
    DeviceConfig sw;
    sw.id = DeviceId{3};
    sw.kind = DeviceKind::Switch;
    sw.name = "sw1";
    sw.interfaces.push_back({"port1", doc_mac(0x11), std::nullopt});
    sw.interfaces.push_back({"port2", doc_mac(0x12), std::nullopt});
    config.devices.push_back(sw);
    const LinkConfig first = cable(1, 1, 3);
    LinkConfig second = cable(2, 2, 3);
    second.b.interface_index = 1;
    config.links.push_back(first);
    config.links.push_back(second);
    return config;
}

} // namespace

TEST_CASE("a switch joined to two hosts is valid", "[network_config]") {
    CHECK(validate(two_hosts_on_a_switch()).empty());
}

TEST_CASE("a switch with no cables is valid", "[network_config]") {
    NetworkConfig config = two_hosts_on_a_switch();
    config.links.clear();
    CHECK(validate(config).empty());
}

TEST_CASE("a switch port with an IPv4 address is an error", "[network_config]") {
    NetworkConfig config = two_hosts_on_a_switch();
    // Even a valid address: a switch has no use for one.
    config.devices[2].interfaces[1].ipv4 = Ipv4Prefix{make_ipv4_address(192, 0, 2, 9), 24};
    require_one_device_problem(validate(config), ProblemKind::SwitchIpv4Address, 3);
}

TEST_CASE("a switch port's address is not checked any further", "[network_config]") {
    NetworkConfig config = two_hosts_on_a_switch();
    // A loopback address, which on a host would be its own error.
    config.devices[2].interfaces[0].ipv4 = Ipv4Prefix{make_ipv4_address(127, 0, 0, 1), 8};
    require_one_device_problem(validate(config), ProblemKind::SwitchIpv4Address, 3);
}

TEST_CASE("a switch with a default gateway is an error", "[network_config]") {
    NetworkConfig config = two_hosts_on_a_switch();
    config.devices[2].default_gateway = make_ipv4_address(192, 0, 2, 254);
    require_one_device_problem(validate(config), ProblemKind::SwitchDefaultGateway, 3);
}

// --- Loops of switches -------------------------------------------------------------

namespace {

// A switch with four ports and MAC addresses ...:<id><port>, so no two clash.
DeviceConfig four_port_switch(std::uint32_t id, std::string name) {
    DeviceConfig sw;
    sw.id = DeviceId{id};
    sw.kind = DeviceKind::Switch;
    sw.name = std::move(name);
    for (std::uint32_t port = 0; port < 4; ++port) {
        const auto mac_last_byte = static_cast<std::uint8_t>((id * 16) + port);
        sw.interfaces.push_back(
            {"port" + std::to_string(port + 1), doc_mac(mac_last_byte), std::nullopt});
    }
    return sw;
}

// Switches SW-1 to SW-n, with ids 1 to n and no cables.
NetworkConfig switches(std::uint32_t count) {
    NetworkConfig config;
    for (std::uint32_t id = 1; id <= count; ++id) {
        config.devices.push_back(four_port_switch(id, "SW-" + std::to_string(id)));
    }
    return config;
}

// Joins two switches with a new link, on the first free port of each (the
// links of this test are the only ones, so a port is free when no earlier
// link uses it).
void join(NetworkConfig& config, std::uint32_t switch_a, std::uint32_t switch_b) {
    const auto free_port = [&config](std::uint32_t device) {
        std::uint32_t used = 0;
        for (const LinkConfig& link : config.links) {
            used += static_cast<std::uint32_t>(link.a.device == DeviceId{device});
            used += static_cast<std::uint32_t>(link.b.device == DeviceId{device});
        }
        return used;
    };
    LinkConfig link;
    link.id = LinkId{static_cast<std::uint32_t>(config.links.size() + 1)};
    link.a = {DeviceId{switch_a}, free_port(switch_a)};
    link.b = {DeviceId{switch_b}, free_port(switch_b)};
    config.links.push_back(link);
}

std::vector<Problem> loops_of(const NetworkConfig& config) {
    std::vector<Problem> loops;
    for (const Problem& problem : validate(config)) {
        if (problem.kind == ProblemKind::SwitchLoop) {
            loops.push_back(problem);
        }
    }
    return loops;
}

std::string storm_message(const std::string& names) {
    return names + " form a loop: without STP, a broadcast frame will circle forever "
                   "(broadcast storm); remove one of the cables of the loop";
}

} // namespace

TEST_CASE("a line of switches has no loop", "[network_config][loop]") {
    NetworkConfig config = switches(3);
    join(config, 1, 2);
    join(config, 2, 3);
    CHECK(validate(config).empty());
}

TEST_CASE("a star of switches has no loop", "[network_config][loop]") {
    NetworkConfig config = switches(4);
    join(config, 1, 2);
    join(config, 1, 3);
    join(config, 1, 4);
    CHECK(validate(config).empty());
}

TEST_CASE("a triangle of switches is one loop, a warning on its last link",
          "[network_config][loop]") {
    NetworkConfig config = switches(3);
    join(config, 1, 2);
    join(config, 2, 3);
    join(config, 3, 1);
    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::SwitchLoop);
    CHECK(problems[0].severity == Severity::Warning);
    CHECK(problems[0].link == LinkId{3});
    CHECK_FALSE(problems[0].device.has_value());
    CHECK(problems[0].message == storm_message("\"SW-1\", \"SW-2\" and \"SW-3\""));
    CHECK_FALSE(has_errors(problems)); // running the loop is the lesson
}

TEST_CASE("a loop reads from its first switch whichever link closes it", "[network_config][loop]") {
    NetworkConfig config = switches(4);
    // The square SW-1, SW-2, SW-4, SW-3, built from the far side.
    join(config, 4, 3);
    join(config, 2, 4);
    join(config, 3, 1);
    join(config, 1, 2);
    const std::vector<Problem> loops = loops_of(config);
    REQUIRE(loops.size() == 1);
    CHECK(loops[0].link == LinkId{4});
    CHECK(loops[0].message == storm_message("\"SW-1\", \"SW-2\", \"SW-4\" and \"SW-3\""));
}

TEST_CASE("two switches with two cables are a loop", "[network_config][loop]") {
    NetworkConfig config = switches(2);
    join(config, 1, 2);
    join(config, 2, 1);
    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::SwitchLoop);
    CHECK(problems[0].link == LinkId{2});
    CHECK(problems[0].message == storm_message("\"SW-1\" and \"SW-2\""));
}

TEST_CASE("two separate loops give two warnings", "[network_config][loop]") {
    NetworkConfig config = switches(5);
    join(config, 1, 2); // link 1
    join(config, 1, 2); // link 2: the first loop
    join(config, 3, 4); // link 3
    join(config, 4, 5); // link 4
    join(config, 5, 3); // link 5: the second loop
    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].link == LinkId{2});
    CHECK(problems[0].message == storm_message("\"SW-1\" and \"SW-2\""));
    CHECK(problems[1].link == LinkId{5});
    CHECK(problems[1].message == storm_message("\"SW-3\", \"SW-4\" and \"SW-5\""));
}

TEST_CASE("four switches all joined are three independent loops", "[network_config][loop]") {
    NetworkConfig config = switches(4);
    join(config, 1, 2); // links 1 to 3 join the groups
    join(config, 1, 3);
    join(config, 1, 4);
    join(config, 2, 3); // each later link closes a triangle through SW-1
    join(config, 2, 4);
    join(config, 3, 4);
    const std::vector<Problem> loops = loops_of(config);
    REQUIRE(loops.size() == 3);
    CHECK(loops[0].message == storm_message("\"SW-1\", \"SW-2\" and \"SW-3\""));
    CHECK(loops[1].message == storm_message("\"SW-1\", \"SW-2\" and \"SW-4\""));
    CHECK(loops[2].message == storm_message("\"SW-1\", \"SW-3\" and \"SW-4\""));
}

TEST_CASE("a host with two cables does not close a loop", "[network_config][loop]") {
    NetworkConfig config = switches(2);
    DeviceConfig pc = host(3, "pc", 0x01);
    pc.interfaces.push_back({"eth1", doc_mac(0x02), std::nullopt});
    config.devices.push_back(pc);
    join(config, 1, 2);
    LinkConfig to_sw1 = cable(2, 3, 1);
    to_sw1.b.interface_index = 1;
    LinkConfig to_sw2 = cable(3, 3, 2);
    to_sw2.a.interface_index = 1;
    to_sw2.b.interface_index = 1;
    config.links.push_back(to_sw1);
    config.links.push_back(to_sw2);
    // A host does not pass frames on from one card to the other.
    CHECK(validate(config).empty());
}

TEST_CASE("a link with an error closes no loop", "[network_config][loop]") {
    NetworkConfig config = switches(2);
    join(config, 1, 2);
    join(config, 1, 2);
    config.links[1].a.interface_index = 0; // already used by link 1
    require_one_link_problem(validate(config), ProblemKind::InterfaceAlreadyLinked, 2);
}

TEST_CASE("loop warnings come after every other problem", "[network_config][loop]") {
    NetworkConfig config = switches(2);
    join(config, 1, 2);
    join(config, 1, 2);
    config.links.push_back(cable(3, 1, 9)); // no device 9
    const std::vector<Problem> problems = validate(config);
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].kind == ProblemKind::MissingDevice);
    CHECK(problems[1].kind == ProblemKind::SwitchLoop);
}
