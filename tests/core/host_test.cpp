#include <netsim/arp.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using netsim::advance_until;
using netsim::arp_cache;
using netsim::ArpEntry;
using netsim::ArpOperationReply;
using netsim::ArpOperationRequest;
using netsim::ArpPacket;
using netsim::BroadcastMac;
using netsim::create_simulation;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::EtherTypeArp;
using netsim::EtherTypeIpv4;
using netsim::host_counters;
using netsim::HostCounters;
using netsim::Ipv4Address;
using netsim::Ipv4Header;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::Millisecond;
using netsim::NetworkConfig;
using netsim::Result;
using netsim::schedule_command;
using netsim::Second;
using netsim::send_failures;
using netsim::SendFailure;
using netsim::SendFailureReason;
using netsim::SendIpv4Packet;
using netsim::SimTime;
using netsim::Simulation;
using netsim::Transmission;
using netsim::transmissions;

namespace {

constexpr std::uint64_t Unlimited = 1'000'000;

// RFC 9542 reserves 00-00-5E-00-53-00 to -FF for documentation.
constexpr MacAddress doc_mac(std::uint8_t last) {
    return MacAddress{{0x00, 0x00, 0x5E, 0x00, 0x53, last}};
}

// RFC 5737 reserves 192.0.2.0/24 (TEST-NET-1) and 198.51.100.0/24 for
// documentation.
constexpr Ipv4Address doc_ip(std::uint8_t last) {
    return make_ipv4_address(192, 0, 2, last);
}

constexpr MacAddress MacA = doc_mac(0x01);
constexpr MacAddress MacB = doc_mac(0x02);
constexpr Ipv4Address IpA = doc_ip(1);
constexpr Ipv4Address IpB = doc_ip(2);
constexpr Ipv4Address Nobody = doc_ip(99);
constexpr Ipv4Address Elsewhere = make_ipv4_address(198, 51, 100, 7);
constexpr Ipv4Address Gateway = doc_ip(254);

// A 60-byte frame takes (60 + 12) * 8 ns at 1 Gb/s, plus 500 ns of cable.
constexpr SimTime ArpFrameDelay = 1076;

DeviceConfig host(std::uint32_t id, std::string name, MacAddress mac, Ipv4Address ip) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Host;
    device.name = std::move(name);
    netsim::InterfaceConfig eth0;
    eth0.name = "eth0";
    eth0.mac = mac;
    eth0.ipv4 = Ipv4Prefix{ip, 24};
    device.interfaces.push_back(eth0);
    return device;
}

// A (192.0.2.1/24, device 1) and B (192.0.2.2/24, device 2) on one cable.
NetworkConfig two_hosts() {
    NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA));
    config.devices.push_back(host(2, "b", MacB, IpB));
    LinkConfig link;
    link.id = LinkId{1};
    link.a = {DeviceId{1}, 0};
    link.b = {DeviceId{2}, 0};
    config.links.push_back(link);
    return config;
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

// An ICMP echo reply that no ping is waiting for: hosts accept it and ignore
// it, so these tests see only the packets they send (a request would be
// answered; ping_test.cpp covers that).
std::vector<std::uint8_t> echo(std::uint16_t sequence) {
    netsim::IcmpEcho reply;
    reply.is_reply = true;
    reply.identifier = 0x1234;
    reply.sequence = sequence;
    return netsim::build_icmp_echo(reply);
}

// Schedules a packet from A; returns whether that worked.
bool send_from_a(Simulation& simulation, SimTime time, Ipv4Address destination,
                 std::uint16_t sequence = 1) {
    SendIpv4Packet send;
    send.device = DeviceId{1};
    send.destination = destination;
    send.protocol = netsim::Ipv4ProtocolIcmp;
    send.payload = echo(sequence);
    return schedule_command(simulation, time, send).has_value();
}

netsim::EthernetHeader ethernet_header(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    return frame ? frame.value().header : netsim::EthernetHeader{};
}

// The ARP packet in a frame, or empty when it is not a valid one.
std::optional<ArpPacket> arp_in(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    if (!frame || frame.value().header.ether_type != EtherTypeArp) {
        return std::nullopt;
    }
    const Result<ArpPacket> arp = netsim::parse_arp_packet(frame.value().payload);
    if (!arp) {
        return std::nullopt;
    }
    return arp.value();
}

// The header of the IPv4 packet in a frame, or empty when it is not a valid
// one: parse_ipv4_packet checks the version, the lengths and the checksum.
std::optional<Ipv4Header> ipv4_in(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    if (!frame || frame.value().header.ether_type != EtherTypeIpv4) {
        return std::nullopt;
    }
    const Result<netsim::Ipv4Packet> packet = netsim::parse_ipv4_packet(frame.value().payload);
    if (!packet) {
        return std::nullopt;
    }
    return packet.value().received.header;
}

bool is_arp_request(const Transmission& t, Ipv4Address sender, Ipv4Address target) {
    const std::optional<ArpPacket> arp = arp_in(t);
    return arp.has_value() && arp->operation == ArpOperationRequest && arp->sender_ip == sender &&
           arp->target_ip == target && arp->target_mac == MacAddress{} &&
           ethernet_header(t).destination == BroadcastMac;
}

std::vector<ArpEntry> cache_of(const Simulation& simulation, std::uint32_t device) {
    const std::optional<std::span<const ArpEntry>> cache = arp_cache(simulation, DeviceId{device});
    if (!cache.has_value()) {
        return {};
    }
    return {cache->begin(), cache->end()};
}

} // namespace

TEST_CASE("The first packet is preceded by an ARP request and reply; the second is not", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, IpB, 1));
    REQUIRE(send_from_a(sim, 1 * Millisecond, IpB, 2));
    advance_until(sim, 1 * Second, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 4);

    // A broadcasts: who has 192.0.2.2? Tell 192.0.2.1.
    CHECK(record[0].sender == DeviceId{1});
    CHECK(record[0].start_time == 0);
    CHECK(is_arp_request(record[0], IpA, IpB));
    CHECK(ethernet_header(record[0]).source == MacA);

    // B answers A alone: 192.0.2.2 is at MacB.
    const ArpPacket reply = arp_in(record[1]).value_or(ArpPacket{});
    CHECK(record[1].sender == DeviceId{2});
    CHECK(record[1].start_time == ArpFrameDelay);
    CHECK(ethernet_header(record[1]).destination == MacA);
    CHECK(reply.operation == ArpOperationReply);
    CHECK(reply.sender_mac == MacB);
    CHECK(reply.sender_ip == IpB);
    CHECK(reply.target_mac == MacA);
    CHECK(reply.target_ip == IpA);

    // Then the packet, as soon as the reply is in.
    const Ipv4Header first = ipv4_in(record[2]).value_or(Ipv4Header{});
    CHECK(record[2].sender == DeviceId{1});
    CHECK(record[2].start_time == 2 * ArpFrameDelay);
    CHECK(ethernet_header(record[2]).destination == MacB);
    CHECK(first.source == IpA);
    CHECK(first.destination == IpB);
    CHECK(first.protocol == netsim::Ipv4ProtocolIcmp);
    CHECK(first.ttl == 64);
    CHECK(first.identification == 1);

    // The second packet finds MacB in the cache and goes out at once.
    const Ipv4Header second = ipv4_in(record[3]).value_or(Ipv4Header{});
    CHECK(record[3].start_time == 1 * Millisecond);
    CHECK(ethernet_header(record[3]).destination == MacB);
    CHECK(second.identification == 2);

    const HostCounters b = host_counters(sim, DeviceId{2}).value_or(HostCounters{});
    CHECK(b.ipv4_delivered == 2);
    CHECK(send_failures(sim).empty());
}

TEST_CASE("The target of an ARP request learns the asker's address", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, IpB));

    advance_until(sim, ArpFrameDelay - 1, Unlimited);
    CHECK(cache_of(sim, 2).empty());

    advance_until(sim, ArpFrameDelay, Unlimited); // the request is in; no reply yet
    REQUIRE(transmissions(sim).size() == 2);      // the reply has only just started
    const std::vector<ArpEntry> expected{ArpEntry{0, IpA, MacA, ArpFrameDelay}};
    CHECK(cache_of(sim, 2) == expected);
    CHECK(cache_of(sim, 1).empty());

    advance_until(sim, 2 * ArpFrameDelay, Unlimited);
    const std::vector<ArpEntry> learned{ArpEntry{0, IpB, MacB, 2 * ArpFrameDelay}};
    CHECK(cache_of(sim, 1) == learned);
}

TEST_CASE("Packets sent together wait for one ARP reply and then go out in order", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, IpB, 1));
    REQUIRE(send_from_a(sim, 0, IpB, 2));
    REQUIRE(send_from_a(sim, 0, IpB, 3));
    advance_until(sim, 1 * Second, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 5);
    CHECK(is_arp_request(record[0], IpA, IpB));
    CHECK(arp_in(record[1]).value_or(ArpPacket{}).operation == ArpOperationReply);
    for (std::size_t i = 2; i < 5; ++i) {
        const Ipv4Header header = ipv4_in(record[i]).value_or(Ipv4Header{});
        CHECK(header.destination == IpB);
        CHECK(header.identification == i - 1); // 1, 2, 3: the order they were sent in
    }
    // They leave one after the other: each waits for the cable to be free.
    CHECK(record[2].start_time == 2 * ArpFrameDelay);
    CHECK(record[3].start_time > record[2].start_time);
    CHECK(record[4].start_time > record[3].start_time);
}

TEST_CASE("An address nobody has is asked for three times, then the packet fails", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, Nobody));

    advance_until(sim, (3 * Second) - 1, Unlimited);
    CHECK(send_failures(sim).empty());
    advance_until(sim, 10 * Second, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(is_arp_request(record[i], IpA, Nobody));
        CHECK(record[i].start_time == i * Second);
    }

    const std::span<const SendFailure> failures = send_failures(sim);
    REQUIRE(failures.size() == 1);
    CHECK(failures[0].time == 3 * Second);
    CHECK(failures[0].device == DeviceId{1});
    CHECK(failures[0].destination == Nobody);
    CHECK(failures[0].protocol == netsim::Ipv4ProtocolIcmp);
    CHECK(failures[0].payload == echo(1));
    CHECK(failures[0].reason == SendFailureReason::HostUnreachable);
    CHECK(cache_of(sim, 1).empty());
}

TEST_CASE("Every packet waiting for an address that never answers fails", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, Nobody, 1));
    REQUIRE(send_from_a(sim, 1500 * Millisecond, Nobody, 2)); // between two requests
    advance_until(sim, 10 * Second, Unlimited);

    CHECK(transmissions(sim).size() == 3); // the second packet asks nothing new
    const std::span<const SendFailure> failures = send_failures(sim);
    REQUIRE(failures.size() == 2);
    CHECK(failures[0].payload == echo(1));
    CHECK(failures[1].payload == echo(2));
    CHECK(failures[1].time == 3 * Second);
}

TEST_CASE("At most 100 packets wait for an address; the oldest is dropped", "[host]") {
    Simulation sim = start(two_hosts());
    for (std::uint16_t i = 1; i <= 101; ++i) {
        REQUIRE(send_from_a(sim, 0, Nobody, i));
    }
    advance_until(sim, 10 * Second, Unlimited);

    const HostCounters a = host_counters(sim, DeviceId{1}).value_or(HostCounters{});
    CHECK(a.arp_waiting_dropped == 1);
    const std::span<const SendFailure> failures = send_failures(sim);
    REQUIRE(failures.size() == 100);
    CHECK(failures[0].payload == echo(2));
    CHECK(failures[99].payload == echo(101));
}

TEST_CASE("An ARP entry expires 60 seconds after it was confirmed", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, IpB, 1));
    REQUIRE(send_from_a(sim, 59 * Second, IpB, 2)); // still in the cache
    REQUIRE(send_from_a(sim, 61 * Second, IpB, 3)); // 61 s after the reply: gone
    advance_until(sim, 62 * Second, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 7);
    CHECK(ipv4_in(record[3]).has_value()); // at 59 s, with no ARP
    CHECK(record[3].start_time == 59 * Second);
    CHECK(is_arp_request(record[4], IpA, IpB));
    CHECK(record[4].start_time == 61 * Second);
    CHECK(arp_in(record[5]).value_or(ArpPacket{}).operation == ArpOperationReply);
    CHECK(ipv4_in(record[6]).value_or(Ipv4Header{}).identification == 3);
}

TEST_CASE("A destination off the subnet fails at once without a gateway", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 5 * Millisecond, Elsewhere));
    advance_until(sim, 10 * Second, Unlimited);

    CHECK(transmissions(sim).empty());
    const std::span<const SendFailure> failures = send_failures(sim);
    REQUIRE(failures.size() == 1);
    CHECK(failures[0].time == 5 * Millisecond);
    CHECK(failures[0].destination == Elsewhere);
    CHECK(failures[0].reason == SendFailureReason::NetworkUnreachable);
}

TEST_CASE("A destination off the subnet goes through the gateway", "[host]") {
    NetworkConfig config = two_hosts();
    config.devices[0].default_gateway = Gateway;
    Simulation sim = start(config);
    REQUIRE(send_from_a(sim, 0, Elsewhere));
    advance_until(sim, 1 * Millisecond, Unlimited);

    // The ARP request asks for the gateway, not for the destination.
    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 1);
    CHECK(is_arp_request(record[0], IpA, Gateway));
}

TEST_CASE("A packet through a gateway goes to the gateway's MAC address", "[host]") {
    // B plays the gateway: its MAC address is the one the frame needs.
    NetworkConfig config = two_hosts();
    config.devices[0].default_gateway = IpB;
    Simulation sim = start(config);
    REQUIRE(send_from_a(sim, 0, Elsewhere));
    advance_until(sim, 1 * Millisecond, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 3);
    CHECK(ethernet_header(record[2]).destination == MacB);
    CHECK(ipv4_in(record[2]).value_or(Ipv4Header{}).destination == Elsewhere);
    // B is not 198.51.100.7, and hosts never forward.
    const HostCounters b = host_counters(sim, DeviceId{2}).value_or(HostCounters{});
    CHECK(b.ipv4_not_for_us == 1);
    CHECK(b.ipv4_delivered == 0);
}

TEST_CASE("An ARP request for a third address gets no answer", "[host]") {
    Simulation sim = start(two_hosts());
    REQUIRE(send_from_a(sim, 0, doc_ip(3)));
    advance_until(sim, 1 * Millisecond, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 1); // only the request
    CHECK(is_arp_request(record[0], IpA, doc_ip(3)));
    // B heard it, but it was not for B, and B knew nothing about A.
    CHECK(cache_of(sim, 2).empty());
}

TEST_CASE("Running out of the IP identification wraps around to 0", "[host]") {
    Simulation sim = start(two_hosts());
    // 65537 packets would take long; instead the counter is set close to the end.
    std::get<netsim::detail::HostState>(sim.devices[0].state).next_identification = 0xFFFF;
    REQUIRE(send_from_a(sim, 0, IpB, 1));
    REQUIRE(send_from_a(sim, 0, IpB, 2));
    advance_until(sim, 1 * Second, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 4);
    CHECK(ipv4_in(record[2]).value_or(Ipv4Header{}).identification == 0xFFFF);
    CHECK(ipv4_in(record[3]).value_or(Ipv4Header{}).identification == 0);
}

TEST_CASE("A host without an IPv4 address cannot send", "[host]") {
    NetworkConfig config = two_hosts();
    config.devices[0].interfaces[0].ipv4.reset();
    Simulation sim = start(config);
    REQUIRE(send_from_a(sim, 0, IpB));
    advance_until(sim, 1 * Second, Unlimited);

    CHECK(transmissions(sim).empty());
    REQUIRE(send_failures(sim).size() == 1);
    CHECK(send_failures(sim)[0].reason == SendFailureReason::NetworkUnreachable);
}

TEST_CASE("An IPv4 payload over 1480 bytes is refused when scheduled", "[host]") {
    Simulation sim = start(two_hosts());
    SendIpv4Packet send;
    send.device = DeviceId{1};
    send.destination = IpB;
    send.payload.resize(1481);
    CHECK_FALSE(schedule_command(sim, 0, send).has_value());
    send.payload.resize(1480);
    CHECK(schedule_command(sim, 0, send).has_value());

    send.device = DeviceId{9};
    CHECK_FALSE(schedule_command(sim, 0, send).has_value());
}

TEST_CASE("Packets that are invalid or for others are dropped and counted", "[host]") {
    Simulation sim = start(two_hosts());
    // A good packet first, to copy. Then two broken ones are handed straight
    // to B's stack: one with a wrong checksum, one too short.
    REQUIRE(send_from_a(sim, 0, IpB));
    advance_until(sim, 1 * Millisecond, Unlimited);

    std::vector<std::uint8_t> packet;
    {
        const std::span<const Transmission> record = transmissions(sim);
        REQUIRE(record.size() == 3);
        const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(record[2].frame);
        REQUIRE(frame);
        packet.assign(frame.value().payload.begin(), frame.value().payload.end());
    }
    std::vector<std::uint8_t> corrupted = packet;
    corrupted[8] = 1; // the TTL changes, the checksum does not

    netsim::detail::HostActions actions;
    auto& b = std::get<netsim::detail::HostState>(sim.devices[1].state);
    const DeviceConfig& b_config = sim.config.devices[1];
    netsim::EthernetHeader header;
    header.destination = MacB;
    header.source = MacA;
    header.ether_type = EtherTypeIpv4;
    const std::vector<std::vector<std::uint8_t>> payloads{
        corrupted,
        {0x45, 0x00},
    };
    for (const std::vector<std::uint8_t>& payload : payloads) {
        const Result<std::vector<std::uint8_t>> frame =
            netsim::build_ethernet_frame(header, payload);
        REQUIRE(frame);
        netsim::detail::host_receive_frame(b, b_config, 0, 0, frame.value(), actions);
    }
    CHECK(b.counters.ipv4_invalid == 2);
    CHECK(b.counters.ipv4_delivered == 1);
    CHECK(actions.frames.empty());
}
