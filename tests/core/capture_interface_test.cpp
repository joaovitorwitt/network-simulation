// capture_interface(): what one interface saw, as tcpdump -i shows it (#70).
//
//     PC-A (1) eth0 --- link 1 --- port1 |
//     PC-B (2) eth0 --- link 2 --- port2 | SW-1 (4)
//     PC-C (3) eth0 --- link 3 --- port3 |
//
// A pings B once. The switch floods A's ARP request to B and C, then sends
// everything else to A or B alone, so C sees one frame and A the whole ping.

#include <netsim/ethernet.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::DeviceId;
using netsim::LinkId;
using netsim::PcapRecord;
using netsim::Result;
using netsim::SimTime;
using netsim::Transmission;

namespace {

constexpr DeviceId HostA{1};
constexpr DeviceId HostB{2};
constexpr DeviceId HostC{3};
constexpr DeviceId SwitchId{4};
constexpr std::uint32_t Ports = 3;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
netsim::MacAddress mac_of(std::uint8_t last) {
    netsim::MacAddress mac{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x00}};
    mac.bytes[5] = last;
    return mac;
}

netsim::DeviceConfig host(std::uint32_t id, std::string name) {
    const auto last = static_cast<std::uint8_t>(id);
    netsim::DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = netsim::DeviceKind::Host;
    device.name = std::move(name);
    const netsim::Ipv4Prefix prefix{netsim::make_ipv4_address(192, 0, 2, last), 24};
    device.interfaces.push_back({"eth0", mac_of(last), prefix});
    return device;
}

netsim::NetworkConfig three_hosts_and_a_switch() {
    netsim::NetworkConfig config;
    config.devices.push_back(host(1, "PC-A"));
    config.devices.push_back(host(2, "PC-B"));
    config.devices.push_back(host(3, "PC-C"));
    netsim::DeviceConfig sw;
    sw.id = SwitchId;
    sw.kind = netsim::DeviceKind::Switch;
    sw.name = "SW-1";
    for (std::uint32_t port = 0; port < Ports; ++port) {
        const auto last = static_cast<std::uint8_t>(0x11 + port);
        sw.interfaces.push_back({"port" + std::to_string(port + 1), mac_of(last), std::nullopt});
    }
    config.devices.push_back(sw);
    for (std::uint32_t port = 0; port < Ports; ++port) {
        netsim::LinkConfig link;
        link.id = LinkId{port + 1};
        link.a = {DeviceId{port + 1}, 0};
        link.b = {SwitchId, port};
        config.links.push_back(link);
    }
    return config;
}

// The network above after one ping from A to B, run for a second.
Result<netsim::Simulation> pinged() {
    Result<netsim::Simulation> created = netsim::create_simulation(three_hosts_and_a_switch());
    if (!created) {
        return created;
    }
    netsim::StartPing ping;
    ping.device = HostA;
    ping.destination = netsim::make_ipv4_address(192, 0, 2, 2);
    ping.count = 1;
    const Result<void> scheduled = netsim::schedule_command(created.value(), 0, ping);
    if (!scheduled) {
        return scheduled.error();
    }
    netsim::advance_until(created.value(), netsim::Second, 1'000'000);
    return created;
}

// The delivered transmissions on one link, in the order of the record.
std::vector<Transmission> on_link(std::span<const Transmission> record, LinkId link) {
    std::vector<Transmission> found;
    for (const Transmission& transmission : record) {
        if (transmission.outcome == netsim::TransmissionOutcome::Delivered &&
            transmission.link == link) {
            found.push_back(transmission);
        }
    }
    return found;
}

std::uint16_t ether_type_of(const PcapRecord& record) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
    return frame ? frame.value().header.ether_type : std::uint16_t{0};
}

netsim::MacAddress destination_of(const PcapRecord& record) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
    return frame ? frame.value().header.destination : netsim::MacAddress{};
}

} // namespace

TEST_CASE("C's interface sees only the flooded ARP request", "[pcap][capture]") {
    const Result<netsim::Simulation> sim = pinged();
    INFO((sim ? "" : sim.error().message));
    REQUIRE(sim.has_value());
    const std::span<const Transmission> record = netsim::transmissions(sim.value());

    const std::vector<PcapRecord> seen =
        netsim::capture_interface(record, sim.value().config, HostC, 0);
    REQUIRE(seen.size() == 1);
    CHECK(ether_type_of(seen[0]) == netsim::EtherTypeArp);
    CHECK(netsim::is_broadcast(destination_of(seen[0])));

    // C received it, so the time is when it arrived on C, not when the switch
    // began to send it: what tcpdump on C would print.
    const std::vector<Transmission> flooded = on_link(record, LinkId{3});
    REQUIRE(flooded.size() == 1);
    CHECK(flooded[0].sender == SwitchId);
    CHECK(seen[0].time == flooded[0].arrival_time.value_or(0));
    CHECK(seen[0].time > flooded[0].start_time);
    CHECK(seen[0].data == flooded[0].frame);

    // The cable capture of the same link stamps the start instead.
    const std::vector<PcapRecord> cable = netsim::capture_link(record, LinkId{3});
    REQUIRE(cable.size() == 1);
    CHECK(cable[0].time == flooded[0].start_time);
}

TEST_CASE("A's interface sees the whole ping, sent at start and received at arrival",
          "[pcap][capture]") {
    const Result<netsim::Simulation> sim = pinged();
    INFO((sim ? "" : sim.error().message));
    REQUIRE(sim.has_value());
    const std::span<const Transmission> record = netsim::transmissions(sim.value());

    const std::vector<PcapRecord> seen =
        netsim::capture_interface(record, sim.value().config, HostA, 0);
    const std::vector<Transmission> cable = on_link(record, LinkId{1});
    // ARP request, ARP reply, echo request, echo reply.
    REQUIRE(seen.size() == 4);
    REQUIRE(cable.size() == 4);

    const netsim::MacAddress mac_a = mac_of(1);
    CHECK(ether_type_of(seen[0]) == netsim::EtherTypeArp);
    CHECK(netsim::is_broadcast(destination_of(seen[0])));
    CHECK(ether_type_of(seen[1]) == netsim::EtherTypeArp);
    CHECK(destination_of(seen[1]) == mac_a);
    CHECK(ether_type_of(seen[2]) == netsim::EtherTypeIpv4);
    CHECK(destination_of(seen[2]) != mac_a);
    CHECK(ether_type_of(seen[3]) == netsim::EtherTypeIpv4);
    CHECK(destination_of(seen[3]) == mac_a);

    // Here the order of the record is also the order of the capture.
    for (std::size_t i = 0; i < seen.size(); ++i) {
        INFO("frame " << i + 1);
        const bool sent = cable[i].sender == HostA;
        CHECK(sent == (i % 2 == 0));
        const SimTime expected = sent ? cable[i].start_time : cable[i].arrival_time.value_or(0);
        CHECK(seen[i].time == expected);
        CHECK(seen[i].data == cable[i].frame);
        // Equal times happen: A sends the echo request the instant the ARP
        // reply has arrived, and the capture keeps the reply first.
        if (i > 0) {
            CHECK(seen[i].time >= seen[i - 1].time);
        }
    }
    CHECK(seen[0].time == 0); // the ping starts at time zero
    CHECK(seen[2].time == seen[1].time);

    // The switch's port on the same cable sees the same frames, each at the
    // other end's time: what A sent arrives later, what A got left earlier.
    const std::vector<PcapRecord> port =
        netsim::capture_interface(record, sim.value().config, SwitchId, 0);
    REQUIRE(port.size() == 4);
    CHECK(port[0].time > seen[0].time);
    CHECK(port[1].time < seen[1].time);
    for (std::size_t i = 0; i < port.size(); ++i) {
        CHECK(port[i].data == seen[i].data);
    }
}

TEST_CASE("an interface without a cable, or that does not exist, sees nothing", "[pcap][capture]") {
    netsim::NetworkConfig config = three_hosts_and_a_switch();
    config.links.pop_back(); // C's cable
    Result<netsim::Simulation> sim = netsim::create_simulation(config);
    REQUIRE(sim.has_value());
    netsim::StartPing ping;
    ping.device = HostA;
    ping.destination = netsim::make_ipv4_address(192, 0, 2, 2);
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim.value(), 0, ping).has_value());
    netsim::advance_until(sim.value(), netsim::Second, 1'000'000);
    const std::span<const Transmission> record = netsim::transmissions(sim.value());
    REQUIRE(!record.empty());

    CHECK(netsim::capture_interface(record, config, HostC, 0).empty());
    CHECK(netsim::capture_interface(record, config, SwitchId, 2).empty());
    CHECK(netsim::capture_interface(record, config, HostA, 1).empty());
    CHECK(netsim::capture_interface(record, config, DeviceId{9}, 0).empty());
    CHECK(netsim::capture_interface({}, config, HostA, 0).empty());
    CHECK(!netsim::capture_interface(record, config, HostB, 0).empty());
}

TEST_CASE("a frame still in flight carries its future arrival time", "[pcap][capture]") {
    Result<netsim::Simulation> sim = netsim::create_simulation(three_hosts_and_a_switch());
    REQUIRE(sim.has_value());
    netsim::StartPing ping;
    ping.device = HostA;
    ping.destination = netsim::make_ipv4_address(192, 0, 2, 2);
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim.value(), 0, ping).has_value());
    // The ARP request has left A but not yet reached the switch.
    netsim::advance_until(sim.value(), 1, 1'000);
    const std::span<const Transmission> record = netsim::transmissions(sim.value());
    REQUIRE(record.size() == 1);
    const SimTime arrival = record[0].arrival_time.value_or(0);
    REQUIRE(arrival > netsim::current_time(sim.value()));

    const std::vector<PcapRecord> sent =
        netsim::capture_interface(record, sim.value().config, HostA, 0);
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].time == 0);
    const std::vector<PcapRecord> received =
        netsim::capture_interface(record, sim.value().config, SwitchId, 0);
    REQUIRE(received.size() == 1);
    CHECK(received[0].time == arrival);
}
