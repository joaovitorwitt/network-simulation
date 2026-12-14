#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::advance_until;
using netsim::create_simulation;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::EtherTypeArp;
using netsim::EtherTypeIpv4;
using netsim::host_counters;
using netsim::HostCounters;
using netsim::IcmpEcho;
using netsim::Ipv4Address;
using netsim::Ipv4Header;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::Microsecond;
using netsim::Millisecond;
using netsim::NetworkConfig;
using netsim::next_event_time;
using netsim::ping_data;
using netsim::ping_runs;
using netsim::PingOutcome;
using netsim::PingProbe;
using netsim::PingRun;
using netsim::Result;
using netsim::round_trip_time;
using netsim::schedule_command;
using netsim::Second;
using netsim::send_failures;
using netsim::SendFailureReason;
using netsim::SimTime;
using netsim::Simulation;
using netsim::StartPing;
using netsim::Transmission;
using netsim::TransmissionOutcome;
using netsim::transmissions;

namespace {

constexpr std::uint64_t Unlimited = 1'000'000;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = make_ipv4_address(192, 0, 2, 2);
constexpr Ipv4Address Nobody = make_ipv4_address(192, 0, 2, 99);
constexpr Ipv4Address SubnetBroadcast = make_ipv4_address(192, 0, 2, 255);
constexpr Ipv4Address Elsewhere = make_ipv4_address(198, 51, 100, 7);

// On the default link (1 Gb/s, 8 ns a byte, and 500 ns of cable), a frame of
// n bytes arrives (n + 12) * 8 + 500 ns after it starts (simulation.hpp).
constexpr SimTime frame_delay(SimTime bytes) {
    return ((bytes + 12) * 8) + 500;
}
// ARP: 42 bytes, padded to the 60-byte minimum.
constexpr SimTime ArpDelay = frame_delay(60);
// 56 data bytes + 8 (ICMP) + 20 (IPv4) + 14 (Ethernet) = 98 bytes.
constexpr SimTime EchoDelay = frame_delay(98);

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

// A (192.0.2.1/24, device 1) and B (192.0.2.2/24, device 2), on one cable
// unless `connected` is false.
NetworkConfig two_hosts(bool connected = true) {
    NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA));
    config.devices.push_back(host(2, "b", MacB, IpB));
    if (connected) {
        LinkConfig link;
        link.id = LinkId{1};
        link.a = {DeviceId{1}, 0};
        link.b = {DeviceId{2}, 0};
        config.links.push_back(link);
    }
    return config;
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

StartPing ping_from_a(Ipv4Address destination, std::uint32_t count) {
    StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = destination;
    ping.count = count;
    return ping;
}

std::vector<PingRun> runs_of(const Simulation& simulation, std::uint32_t device) {
    const std::optional<std::span<const PingRun>> runs = ping_runs(simulation, DeviceId{device});
    if (!runs.has_value()) {
        return {};
    }
    return {runs->begin(), runs->end()};
}

// The single ping run of A, or an empty one.
PingRun only_run_of_a(const Simulation& simulation) {
    std::vector<PingRun> runs = runs_of(simulation, 1);
    return runs.size() == 1 ? std::move(runs[0]) : PingRun{};
}

std::uint16_t ether_type(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    return frame ? frame.value().header.ether_type : std::uint16_t{0};
}

// What an echo in a frame says, copied out of the frame.
struct EchoInFrame {
    Ipv4Header ip;
    bool is_reply = false;
    std::uint16_t identifier = 0;
    std::uint16_t sequence = 0;
    std::vector<std::uint8_t> data;
};

std::optional<EchoInFrame> echo_in(std::span<const std::uint8_t> frame_bytes) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(frame_bytes);
    if (!frame || frame.value().header.ether_type != EtherTypeIpv4) {
        return std::nullopt;
    }
    const Result<netsim::Ipv4Packet> packet = netsim::parse_ipv4_packet(frame.value().payload);
    if (!packet) {
        return std::nullopt;
    }
    const Result<netsim::IcmpMessage> message = netsim::parse_icmp_message(packet.value().payload);
    if (!message) {
        return std::nullopt;
    }
    const Result<IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
    if (!echo) {
        return std::nullopt;
    }
    EchoInFrame result;
    result.ip = packet.value().received.header;
    result.is_reply = echo.value().is_reply;
    result.identifier = echo.value().identifier;
    result.sequence = echo.value().sequence;
    result.data.assign(echo.value().data.begin(), echo.value().data.end());
    return result;
}

std::optional<EchoInFrame> echo_in(const Transmission& t) {
    return echo_in(t.frame);
}

// The transmissions that carry echo requests (false) or replies (true).
std::vector<Transmission> echoes(const Simulation& simulation, bool replies) {
    std::vector<Transmission> found;
    for (const Transmission& t : transmissions(simulation)) {
        const std::optional<EchoInFrame> echo = echo_in(t);
        if (echo.has_value() && echo->is_reply == replies) {
            found.push_back(t);
        }
    }
    return found;
}

SimTime rtt(const PingProbe& probe) {
    return round_trip_time(probe).value_or(0);
}

bool all_have_outcome(const PingRun& run, PingOutcome outcome) {
    for (const PingProbe& probe : run.probes) {
        if (probe.outcome != outcome) {
            return false;
        }
    }
    return !run.probes.empty();
}

// A frame with an IPv4 packet carrying an ICMP echo request from A.
std::vector<std::uint8_t> request_frame(const MacAddress& to_mac, Ipv4Address to_ip) {
    const std::vector<std::uint8_t> data = ping_data(8, 0);
    IcmpEcho request;
    request.identifier = 7;
    request.sequence = 1;
    request.data = data;
    const std::vector<std::uint8_t> message = netsim::build_icmp_echo(request);
    Ipv4Header ip;
    ip.protocol = netsim::Ipv4ProtocolIcmp;
    ip.source = IpA;
    ip.destination = to_ip;
    const Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(ip, message);
    netsim::EthernetHeader ethernet;
    ethernet.destination = to_mac;
    ethernet.source = MacA;
    ethernet.ether_type = EtherTypeIpv4;
    const std::vector<std::uint8_t> empty;
    const Result<std::vector<std::uint8_t>> frame =
        netsim::build_ethernet_frame(ethernet, packet ? packet.value() : empty);
    return frame ? frame.value() : empty;
}

} // namespace

TEST_CASE("Ping data is a timestamp and then bytes counting up from 0x10", "[ping]") {
    // 1.5 s: 1 second and 500000 (0x07A120) microseconds, little-endian.
    const std::vector<std::uint8_t> data = ping_data(56, (1 * Second) + (500 * Millisecond));
    REQUIRE(data.size() == 56);
    // clang-format off
    const std::vector<std::uint8_t> timestamp{
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x20, 0xA1, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    // clang-format on
    CHECK(std::vector<std::uint8_t>(data.begin(), data.begin() + 16) == timestamp);
    for (std::size_t i = 16; i < data.size(); ++i) {
        CHECK(data[i] == i); // 0x10, 0x11, ... 0x37
    }

    // Less than 16 bytes: no room for the timestamp, only the counting bytes.
    CHECK(ping_data(8, 5 * Second) == std::vector<std::uint8_t>{0, 1, 2, 3, 4, 5, 6, 7});
    CHECK(ping_data(0, 5 * Second).empty());
    // Byte 256 is 0 again.
    CHECK(ping_data(1472, 0)[256] == 0);
}

TEST_CASE("One ping on a fresh network: ARP request and reply, echo request and reply", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 1)));
    advance_until(sim, 20 * Second, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 4);
    CHECK(ether_type(record[0]) == EtherTypeArp);
    CHECK(ether_type(record[1]) == EtherTypeArp);
    CHECK(record[0].frame.size() == 60);
    CHECK(record[1].frame.size() == 60);
    CHECK(record[2].frame.size() == 98);
    CHECK(record[3].frame.size() == 98);

    // A asks; B answers with the same identifier, sequence number and data.
    const EchoInFrame request = echo_in(record[2]).value_or(EchoInFrame{});
    CHECK(record[2].sender == DeviceId{1});
    CHECK(!request.is_reply);
    CHECK(request.identifier == 1);
    CHECK(request.sequence == 1);
    CHECK(request.data == ping_data(56, 0));
    CHECK(request.ip.source == IpA);
    CHECK(request.ip.destination == IpB);
    CHECK(request.ip.ttl == 64);

    const EchoInFrame reply = echo_in(record[3]).value_or(EchoInFrame{});
    CHECK(record[3].sender == DeviceId{2});
    CHECK(reply.is_reply);
    CHECK(reply.identifier == 1);
    CHECK(reply.sequence == 1);
    CHECK(reply.data == request.data);
    CHECK(reply.ip.source == IpB);
    CHECK(reply.ip.destination == IpA);
    CHECK(reply.ip.ttl == 64);

    const PingRun run = only_run_of_a(sim);
    CHECK(run.identifier == 1);
    CHECK(netsim::finished(run));
    REQUIRE(run.probes.size() == 1);
    const PingProbe& probe = run.probes[0];
    CHECK(probe.sequence == 1);
    CHECK(probe.sent_time == 0);
    CHECK(probe.outcome == PingOutcome::Reply);
    CHECK(probe.outcome_time == record[3].arrival_time);
    CHECK(probe.reply_ttl == 64);
    CHECK(rtt(probe) == (2 * ArpDelay) + (2 * EchoDelay));

    const HostCounters b = host_counters(sim, DeviceId{2}).value_or(HostCounters{});
    CHECK(b.icmp_echo_replies_sent == 1);
}

TEST_CASE("Four requests leave one second apart; only the first waits for ARP", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 4)));
    advance_until(sim, 20 * Second, Unlimited);

    const std::vector<Transmission> requests = echoes(sim, false);
    REQUIRE(requests.size() == 4);
    CHECK(requests[0].start_time == 2 * ArpDelay);
    CHECK(requests[1].start_time == 1 * Second);
    CHECK(requests[2].start_time == 2 * Second);
    CHECK(requests[3].start_time == 3 * Second);
    CHECK(echoes(sim, true).size() == 4);
    CHECK(transmissions(sim).size() == 10); // no second ARP exchange

    const PingRun run = only_run_of_a(sim);
    REQUIRE(run.probes.size() == 4);
    for (std::size_t i = 0; i < 4; ++i) {
        const PingProbe& probe = run.probes[i];
        CHECK(probe.sequence == i + 1);
        CHECK(probe.sent_time == i * Second);
        CHECK(probe.outcome == PingOutcome::Reply);
        // The timestamp in the data is when ping sent it, not when it left.
        CHECK(echo_in(requests[i]).value_or(EchoInFrame{}).data == ping_data(56, i * Second));
    }
    // The link timing formula, exactly: the first includes the ARP exchange.
    CHECK(rtt(run.probes[0]) == (2 * ArpDelay) + (2 * EchoDelay));
    CHECK(rtt(run.probes[1]) == 2 * EchoDelay);
    CHECK(rtt(run.probes[2]) == 2 * EchoDelay);
    CHECK(rtt(run.probes[3]) == 2 * EchoDelay);
    CHECK(netsim::finished(run));
}

TEST_CASE("Pinging an address nobody has gives host unreachable", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 0, ping_from_a(Nobody, 4)));
    advance_until(sim, 100 * Second, Unlimited);

    // Requests 1 to 3 wait for the first three ARP requests (0, 1 and 2 s),
    // which go unanswered. Request 4, sent at 3 s, starts ARP again.
    const PingRun run = only_run_of_a(sim);
    REQUIRE(run.probes.size() == 4);
    CHECK(all_have_outcome(run, PingOutcome::HostUnreachable));
    CHECK(run.probes[0].outcome_time == 3 * Second);
    CHECK(run.probes[1].outcome_time == 3 * Second);
    CHECK(run.probes[2].outcome_time == 3 * Second);
    CHECK(run.probes[3].outcome_time == 6 * Second);
    CHECK(netsim::finished(run));

    CHECK(echoes(sim, false).empty());     // no request ever reached the cable
    CHECK(transmissions(sim).size() == 6); // six ARP requests
    CHECK(send_failures(sim).size() == 4);
    CHECK(!next_event_time(sim).has_value());
}

TEST_CASE("With the cable disconnected nothing comes back and the run still ends", "[ping]") {
    Simulation sim = start(two_hosts(false));
    REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 4)));
    advance_until(sim, 100 * Second, Unlimited);

    for (const Transmission& t : transmissions(sim)) {
        CHECK(t.outcome == TransmissionOutcome::DroppedNotConnected);
        CHECK(ether_type(t) == EtherTypeArp);
    }
    // Linux says the same with no carrier: ARP gets no answer.
    const PingRun run = only_run_of_a(sim);
    REQUIRE(run.probes.size() == 4);
    CHECK(all_have_outcome(run, PingOutcome::HostUnreachable));
    CHECK(netsim::finished(run));
    CHECK(!next_event_time(sim).has_value());
}

TEST_CASE("A request that is never answered times out after 10 seconds", "[ping]") {
    // B is A's gateway, but hosts do not forward: the request dies at B.
    NetworkConfig config = two_hosts();
    config.devices[0].default_gateway = IpB;
    Simulation sim = start(config);
    REQUIRE(schedule_command(sim, 0, ping_from_a(Elsewhere, 1)));

    advance_until(sim, (10 * Second) - 1, Unlimited);
    CHECK(only_run_of_a(sim).probes.at(0).outcome == PingOutcome::Waiting);
    CHECK(!netsim::finished(only_run_of_a(sim)));

    advance_until(sim, 100 * Second, Unlimited);
    const PingRun run = only_run_of_a(sim);
    REQUIRE(run.probes.size() == 1);
    CHECK(run.probes[0].outcome == PingOutcome::NoReply);
    CHECK(run.probes[0].outcome_time == 10 * Second);
    CHECK(!round_trip_time(run.probes[0]).has_value());
    CHECK(netsim::finished(run));
    CHECK(echoes(sim, false).size() == 1);
    CHECK(host_counters(sim, DeviceId{2}).value_or(HostCounters{}).ipv4_not_for_us == 1);
}

TEST_CASE("Without a route the ping stops at once with network unreachable", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 0, ping_from_a(Elsewhere, 4)));
    advance_until(sim, 100 * Second, Unlimited);

    const PingRun run = only_run_of_a(sim);
    REQUIRE(run.probes.size() == 1);
    CHECK(run.probes[0].outcome == PingOutcome::NetworkUnreachable);
    CHECK(run.probes[0].outcome_time == 0);
    CHECK(run.stopped);
    CHECK(netsim::finished(run));
    CHECK(transmissions(sim).empty());
    REQUIRE(send_failures(sim).size() == 1);
    CHECK(send_failures(sim)[0].reason == SendFailureReason::NetworkUnreachable);
}

TEST_CASE("Two pings at once from the same host do not mix their replies", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 2)));
    REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 2)));
    advance_until(sim, 20 * Second, Unlimited);

    const std::vector<PingRun> runs = runs_of(sim, 1);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].identifier == 1);
    CHECK(runs[1].identifier == 2);
    for (const PingRun& run : runs) {
        REQUIRE(run.probes.size() == 2);
        CHECK(all_have_outcome(run, PingOutcome::Reply));
    }
    // Both first requests wait for one ARP reply and leave back to back, so the
    // second comes back one 98-byte frame time (plus gap) later: (98 + 24) * 8.
    constexpr SimTime BackToBack = SimTime{98 + 24} * 8;
    CHECK(rtt(runs[0].probes[0]) == (2 * ArpDelay) + (2 * EchoDelay));
    CHECK(rtt(runs[1].probes[0]) == (2 * ArpDelay) + (2 * EchoDelay) + BackToBack);

    // Each reply carries the identifier of the request it answers.
    const std::vector<Transmission> replies = echoes(sim, true);
    REQUIRE(replies.size() == 4);
    CHECK(echo_in(replies[0]).value_or(EchoInFrame{}).identifier == 1);
    CHECK(echo_in(replies[1]).value_or(EchoInFrame{}).identifier == 2);
}

TEST_CASE("Data sizes of 0, 8 and 1472 bytes work; 1473 is refused", "[ping]") {
    for (const std::size_t size : {std::size_t{0}, std::size_t{8}, std::size_t{1472}}) {
        Simulation sim = start(two_hosts());
        StartPing ping = ping_from_a(IpB, 1);
        ping.data_size = size;
        REQUIRE(schedule_command(sim, 0, ping));
        advance_until(sim, 20 * Second, Unlimited);

        const std::vector<Transmission> requests = echoes(sim, false);
        const std::vector<Transmission> replies = echoes(sim, true);
        REQUIRE(requests.size() == 1);
        REQUIRE(replies.size() == 1);
        // 14 + 20 + 8 + data, padded to 60.
        const std::size_t frame_size = std::max<std::size_t>(42 + size, 60);
        CHECK(requests[0].frame.size() == frame_size);
        CHECK(replies[0].frame.size() == frame_size);
        CHECK(echo_in(requests[0]).value_or(EchoInFrame{}).data == ping_data(size, 0));
        CHECK(echo_in(replies[0]).value_or(EchoInFrame{}).data == ping_data(size, 0));
        CHECK(only_run_of_a(sim).probes.at(0).outcome == PingOutcome::Reply);
    }

    Simulation sim = start(two_hosts());
    StartPing ping = ping_from_a(IpB, 1);
    ping.data_size = 1473;
    CHECK(!schedule_command(sim, 0, ping));
}

TEST_CASE("Ping commands out of range are refused", "[ping]") {
    Simulation sim = start(two_hosts());
    StartPing ping = ping_from_a(IpB, 0);
    CHECK(!schedule_command(sim, 0, ping)); // count 0
    ping.count = 65536;
    CHECK(!schedule_command(sim, 0, ping));
    ping.count = 65535;
    CHECK(schedule_command(sim, 0, ping));

    ping.count = 1;
    ping.ttl = 0;
    CHECK(!schedule_command(sim, 0, ping));

    ping.ttl = 64;
    ping.device = DeviceId{9};
    CHECK(!schedule_command(sim, 0, ping));

    // Linux asks for ping -b; this simulation has no such option yet.
    ping.device = DeviceId{1};
    ping.destination = SubnetBroadcast;
    CHECK(!schedule_command(sim, 0, ping));
    ping.destination = Ipv4Address{0xFFFF'FFFFU};
    CHECK(!schedule_command(sim, 0, ping));
}

TEST_CASE("The TTL of the requests can be chosen; the reply's is the replier's", "[ping]") {
    Simulation sim = start(two_hosts());
    StartPing ping = ping_from_a(IpB, 1);
    ping.ttl = 5;
    REQUIRE(schedule_command(sim, 0, ping));
    advance_until(sim, 20 * Second, Unlimited);

    const std::vector<Transmission> requests = echoes(sim, false);
    REQUIRE(requests.size() == 1);
    CHECK(echo_in(requests[0]).value_or(EchoInFrame{}).ip.ttl == 5);
    CHECK(only_run_of_a(sim).probes.at(0).reply_ttl == 64);
}

TEST_CASE("A host pings its own address without using the cable", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 1 * Second, ping_from_a(IpA, 2)));
    advance_until(sim, 20 * Second, Unlimited);

    CHECK(transmissions(sim).empty());
    const PingRun run = only_run_of_a(sim);
    REQUIRE(run.probes.size() == 2);
    CHECK(all_have_outcome(run, PingOutcome::Reply));
    CHECK(run.probes[0].outcome_time == 1 * Second);
    CHECK(run.probes[1].outcome_time == 2 * Second);
    CHECK(rtt(run.probes[0]) == 0);
    CHECK(run.probes[0].reply_ttl == 64);
    const HostCounters a = host_counters(sim, DeviceId{1}).value_or(HostCounters{});
    CHECK(a.icmp_echo_replies_sent == 2);
}

TEST_CASE("A host answers echo requests to its address but not to a broadcast", "[ping]") {
    const DeviceConfig b = host(2, "b", MacB, IpB);

    netsim::detail::HostState unicast;
    netsim::detail::HostActions unicast_actions;
    netsim::detail::host_receive_frame(unicast, b, 0, 0, request_frame(MacB, IpB), unicast_actions);
    CHECK(unicast.counters.icmp_echo_replies_sent == 1);
    // B learned nothing about A from this packet, so it asks with ARP first.
    REQUIRE(unicast_actions.frames.size() == 1);

    netsim::detail::HostState broadcast;
    netsim::detail::HostActions broadcast_actions;
    netsim::detail::host_receive_frame(broadcast, b, 0, 0,
                                       request_frame(netsim::BroadcastMac, SubnetBroadcast),
                                       broadcast_actions);
    CHECK(broadcast.counters.ipv4_delivered == 1); // accepted, but not answered
    CHECK(broadcast.counters.icmp_echo_replies_sent == 0);
    CHECK(broadcast_actions.frames.empty());
}

TEST_CASE("A reply that matches no waiting request is ignored", "[ping]") {
    Simulation sim = start(two_hosts());
    REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 1)));
    advance_until(sim, 20 * Second, Unlimited);
    const PingRun before = only_run_of_a(sim);
    REQUIRE(before.probes.at(0).outcome == PingOutcome::Reply);

    // The same reply again (a duplicate), and one for an unknown identifier.
    for (const std::uint16_t identifier : {std::uint16_t{1}, std::uint16_t{99}}) {
        IcmpEcho reply;
        reply.is_reply = true;
        reply.identifier = identifier;
        reply.sequence = 1;
        netsim::SendIpv4Packet send;
        send.device = DeviceId{2};
        send.destination = IpA;
        send.protocol = netsim::Ipv4ProtocolIcmp;
        send.payload = netsim::build_icmp_echo(reply);
        REQUIRE(schedule_command(sim, 21 * Second, send));
    }
    advance_until(sim, 40 * Second, Unlimited);
    CHECK(echoes(sim, true).size() == 3);
    CHECK(only_run_of_a(sim) == before);
}

TEST_CASE("Two runs of the same pings give identical records", "[ping]") {
    const auto run_once = [] {
        Simulation sim = start(two_hosts());
        REQUIRE(schedule_command(sim, 0, ping_from_a(IpB, 4)));
        REQUIRE(schedule_command(sim, 500 * Millisecond, ping_from_a(Nobody, 2)));
        REQUIRE(schedule_command(sim, 700 * Microsecond, ping_from_a(IpA, 1)));
        advance_until(sim, 60 * Second, Unlimited);
        const std::span<const Transmission> record = transmissions(sim);
        return std::pair{std::vector<Transmission>(record.begin(), record.end()), runs_of(sim, 1)};
    };
    const auto first = run_once();
    const auto second = run_once();
    CHECK(first.first.size() > 10);
    CHECK(first == second);
}
