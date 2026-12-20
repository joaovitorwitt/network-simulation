#include <netsim/dissect.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/packet_trace.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "packet_comparison.hpp"

using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::InterfaceConfig;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::Simulation;
using netsim::Transmission;
namespace designer = netsim::designer;

namespace {

constexpr Ipv4Address IpA = netsim::make_ipv4_address(192, 0, 2, 10);
constexpr Ipv4Address IpR1Eth0 = netsim::make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = netsim::make_ipv4_address(198, 51, 100, 10);
constexpr Ipv4Address IpR1Eth1 = netsim::make_ipv4_address(198, 51, 100, 1);

InterfaceConfig port(std::string name, std::uint8_t device, std::uint8_t index) {
    InterfaceConfig result;
    result.name = std::move(name);
    result.mac = MacAddress{{0x02, 0x00, 0x00, 0x00, device, index}};
    return result;
}

DeviceConfig device(std::uint32_t id, DeviceKind kind, std::vector<InterfaceConfig> interfaces) {
    DeviceConfig result;
    result.id = DeviceId{id};
    result.kind = kind;
    result.name = "d" + std::to_string(id);
    result.interfaces = std::move(interfaces);
    return result;
}

LinkConfig cable(std::uint32_t id, std::uint32_t a, std::uint32_t interface_a, std::uint32_t b,
                 std::uint32_t interface_b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = {DeviceId{a}, interface_a};
    link.b = {DeviceId{b}, interface_b};
    return link;
}

// PC-A (1) - SW (2) - R (3) - PC-B (4): the version 1 scenario, one switch less.
Simulation pinged_network() {
    netsim::NetworkConfig config;
    DeviceConfig a = device(1, DeviceKind::Host, {port("eth0", 1, 0)});
    a.interfaces[0].ipv4 = Ipv4Prefix{IpA, 24};
    a.default_gateway = IpR1Eth0;
    const DeviceConfig sw =
        device(2, DeviceKind::Switch, {port("port1", 2, 0), port("port2", 2, 1)});
    DeviceConfig r = device(3, DeviceKind::Router, {port("eth0", 3, 0), port("eth1", 3, 1)});
    r.interfaces[0].ipv4 = Ipv4Prefix{IpR1Eth0, 24};
    r.interfaces[1].ipv4 = Ipv4Prefix{IpR1Eth1, 24};
    DeviceConfig b = device(4, DeviceKind::Host, {port("eth0", 4, 0)});
    b.interfaces[0].ipv4 = Ipv4Prefix{IpB, 24};
    b.default_gateway = IpR1Eth1;
    config.devices = {a, sw, r, b};
    config.links = {cable(1, 1, 0, 2, 0), cable(2, 2, 1, 3, 0), cable(3, 3, 1, 4, 0)};

    netsim::Result<Simulation> created = netsim::create_simulation(config);
    REQUIRE(created);
    Simulation sim = std::move(created.value());
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = IpB;
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 20 * netsim::Second, 1'000'000);
    return sim;
}

// The hops of the echo request: the first IPv4 packet sent.
std::vector<std::size_t> request_hops(const Simulation& sim) {
    for (const Transmission& t : netsim::transmissions(sim)) {
        if (const auto id = netsim::packet_id(t.frame); id) {
            return netsim::find_packet(netsim::transmissions(sim), *id);
        }
    }
    return {};
}

} // namespace

TEST_CASE("the default hops are the two around the router", "[packet_comparison]") {
    const Simulation sim = pinged_network();
    const std::vector<std::size_t> hops = request_hops(sim);
    REQUIRE(hops.size() == 3); // PC-A to the switch, to the router, to PC-B
    const std::pair<std::size_t, std::size_t> chosen = designer::default_hops(sim, hops);
    CHECK(chosen.first == 1);
    CHECK(chosen.second == 2);
    const std::vector<std::size_t> one{hops[0]};
    CHECK(designer::default_hops(sim, one) == std::pair<std::size_t, std::size_t>{0, 0});
}

TEST_CASE("across a router only the MAC addresses, TTL and checksum differ",
          "[packet_comparison]") {
    const Simulation sim = pinged_network();
    const std::vector<std::size_t> hops = request_hops(sim);
    REQUIRE(hops.size() == 3);
    const std::span<const Transmission> record = netsim::transmissions(sim);
    const std::vector<designer::ComparedRow> rows = designer::compare_dissections(
        netsim::dissect_frame(record[hops[1]].frame), netsim::dissect_frame(record[hops[2]].frame));

    std::vector<std::string> differing;
    for (const designer::ComparedRow& row : rows) {
        if (row.differs) {
            differing.push_back(row.label);
        }
    }
    const std::vector<std::string> expected{"Destination", "Source", "Time to Live",
                                            "Header Checksum"};
    CHECK(differing == expected);
}

TEST_CASE("a field only one frame has gets its own row", "[packet_comparison]") {
    const auto node = [](std::string label, std::string value) {
        netsim::DissectionNode result;
        result.label = std::move(label);
        result.value = std::move(value);
        return result;
    };
    netsim::Dissection first;
    first.nodes = {node("A", "1")};
    netsim::Dissection second;
    second.nodes = {node("B", "2"), node("A", "1"), node("C", "3")};
    const std::vector<designer::ComparedRow> rows = designer::compare_dissections(first, second);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].label == "B");
    CHECK(!rows[0].first.has_value());
    CHECK(rows[0].differs);
    CHECK(rows[1].label == "A");
    CHECK(!rows[1].differs);
    CHECK(rows[2].label == "C");
    CHECK(rows[2].differs);
}

TEST_CASE("a byte differs when it is another or missing", "[packet_comparison]") {
    const std::vector<std::uint8_t> frame{1, 2, 3};
    const std::vector<std::uint8_t> other{1, 9};
    CHECK(!designer::byte_differs(frame, other, 0));
    CHECK(designer::byte_differs(frame, other, 1));
    CHECK(designer::byte_differs(frame, other, 2));
}
