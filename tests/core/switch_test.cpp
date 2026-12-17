#include <netsim/ethernet.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::accepted_frame_count;
using netsim::advance_until;
using netsim::BroadcastMac;
using netsim::create_simulation;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::Direction;
using netsim::expiry_time;
using netsim::Ipv4Address;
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
using netsim::SendIpv4Packet;
using netsim::SendTestFrame;
using netsim::SimTime;
using netsim::Simulation;
using netsim::StartPing;
using netsim::SwitchAction;
using netsim::SwitchAgeingTime;
using netsim::SwitchDecision;
using netsim::SwitchEntry;
using netsim::SwitchLearning;
using netsim::Transmission;
using netsim::TransmissionOutcome;
using netsim::transmissions;
using netsim::detail::live_entries;
using netsim::detail::switch_receive_frame;
using netsim::detail::SwitchState;
using netsim::detail::SwitchVerdict;

namespace {

constexpr std::uint64_t Unlimited = 1'000'000;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr MacAddress MacC{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x03}};
constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = make_ipv4_address(192, 0, 2, 2);
constexpr Ipv4Address IpC = make_ipv4_address(192, 0, 2, 3);

// The group addresses: the first is where STP sends (reserved), the second
// is just past the reserved block, the third an ordinary multicast group.
constexpr MacAddress StpGroup{{0x01, 0x80, 0xC2, 0x00, 0x00, 0x00}};
constexpr MacAddress LastReserved{{0x01, 0x80, 0xC2, 0x00, 0x00, 0x0F}};
constexpr MacAddress PastReserved{{0x01, 0x80, 0xC2, 0x00, 0x00, 0x10}};
constexpr MacAddress SomeGroup{{0x01, 0x00, 0x5E, 0x00, 0x00, 0x01}};

// On the default link (1 Gb/s, 8 ns a byte, and 500 ns of cable), a frame of
// n bytes arrives (n + 12) * 8 + 500 ns after it starts (simulation.hpp).
constexpr SimTime frame_delay(SimTime bytes) {
    return ((bytes + 12) * 8) + 500;
}
// A test frame with a small payload is padded to the 60-byte minimum.
constexpr SimTime SmallFrameDelay = frame_delay(60);

// --- The rules alone --------------------------------------------------------------

std::vector<std::uint8_t> frame(const MacAddress& source, const MacAddress& destination) {
    netsim::EthernetHeader header;
    header.destination = destination;
    header.source = source;
    header.ether_type = netsim::EtherTypeLocalExperimental1;
    const std::vector<std::uint8_t> payload{'h', 'i'};
    Result<std::vector<std::uint8_t>> built = netsim::build_ethernet_frame(header, payload);
    return built ? std::move(built.value()) : std::vector<std::uint8_t>{};
}

// Ports 0 to 3 all have cables.
constexpr std::array<std::uint32_t, 4> FourPorts{0, 1, 2, 3};

SwitchVerdict receive(SwitchState& state, SimTime now, std::uint32_t port, const MacAddress& from,
                      const MacAddress& to) {
    return switch_receive_frame(state, now, port, FourPorts, frame(from, to));
}

// --- A whole network --------------------------------------------------------------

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

DeviceConfig a_switch(std::uint32_t id, std::string name, std::uint32_t ports) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Switch;
    device.name = std::move(name);
    for (std::uint32_t i = 0; i < ports; ++i) {
        netsim::InterfaceConfig port;
        port.name = "port" + std::to_string(i + 1);
        // A locally administered address: 02:00:00:00:<switch>:<port>.
        port.mac.bytes[0] = 0x02;
        port.mac.bytes[4] = static_cast<std::uint8_t>(id);
        port.mac.bytes[5] = static_cast<std::uint8_t>(i);
        device.interfaces.push_back(port);
    }
    return device;
}

// A cable from a device's interface (end a) to a switch port (end b).
LinkConfig cable(std::uint32_t id, std::uint32_t device_a, std::uint32_t interface_a,
                 std::uint32_t device_b, std::uint32_t interface_b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = {DeviceId{device_a}, interface_a};
    link.b = {DeviceId{device_b}, interface_b};
    return link;
}

constexpr DeviceId SwitchId{4};

// A, B and C (devices 1 to 3, 192.0.2.1 to .3/24) on a switch (device 4) with
// four ports: A on port 0 (link 1), B on port 1 (link 2), C on port 2 (link
// 3). Port 3 has no cable.
NetworkConfig three_hosts() {
    NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA));
    config.devices.push_back(host(2, "b", MacB, IpB));
    config.devices.push_back(host(3, "c", MacC, IpC));
    config.devices.push_back(a_switch(4, "sw", 4));
    config.links.push_back(cable(1, 1, 0, 4, 0));
    config.links.push_back(cable(2, 2, 0, 4, 1));
    config.links.push_back(cable(3, 3, 0, 4, 2));
    return config;
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

// A pings B once; the reply is back well within a second.
Simulation ping_a_to_b() {
    Simulation sim = start(three_hosts());
    StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = IpB;
    ping.count = 1;
    REQUIRE(schedule_command(sim, 0, ping));
    advance_until(sim, 1 * Second, Unlimited);
    return sim;
}

std::vector<SwitchDecision> decisions_of(const Simulation& sim) {
    const std::span<const SwitchDecision> all = netsim::switch_decisions(sim);
    return {all.begin(), all.end()};
}

std::vector<SwitchEntry> table_of(const Simulation& sim, DeviceId device) {
    return netsim::switch_table(sim, device).value_or(std::vector<SwitchEntry>{});
}

// The frames that crossed one direction of a link.
std::size_t frames_on(const Simulation& sim, std::uint32_t link, Direction direction) {
    std::size_t count = 0;
    for (const Transmission& t : transmissions(sim)) {
        if (t.link == LinkId{link} && t.direction == direction &&
            t.outcome == TransmissionOutcome::Delivered) {
            ++count;
        }
    }
    return count;
}

SwitchDecision decision(const Simulation& sim, std::uint64_t transmission, std::uint32_t in_port,
                        const MacAddress& source, const MacAddress& destination,
                        SwitchAction action, SwitchLearning learning,
                        std::vector<std::uint32_t> out_ports) {
    SwitchDecision d;
    d.time = transmissions(sim)[static_cast<std::size_t>(transmission)].arrival_time.value_or(0);
    d.device = SwitchId;
    d.in_port = in_port;
    d.transmission = transmission;
    d.source = source;
    d.destination = destination;
    d.action = action;
    d.learning = learning;
    d.out_ports = std::move(out_ports);
    return d;
}

SendTestFrame test_frame(std::uint32_t device, const MacAddress& destination,
                         std::size_t payload_size) {
    SendTestFrame send;
    send.device = DeviceId{device};
    send.interface_index = 0;
    send.destination = destination;
    send.payload.assign(payload_size, 0x42);
    return send;
}

} // namespace

// --- The rules alone ----------------------------------------------------------------

TEST_CASE("an unknown destination is flooded and the source is learned", "[switch]") {
    SwitchState state;
    const SwitchVerdict verdict = receive(state, 5, 1, MacA, MacB);
    CHECK(verdict.action == SwitchAction::Flooded);
    CHECK(verdict.learning == SwitchLearning::Learned);
    CHECK(verdict.out_ports == std::vector<std::uint32_t>{0, 2, 3});
    CHECK(verdict.source == MacA);
    CHECK(verdict.destination == MacB);
    CHECK(state.table == std::vector<SwitchEntry>{{MacA, 1, 5}});
}

TEST_CASE("a known destination is forwarded out of its port only", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 2, MacB, BroadcastMac);
    const SwitchVerdict verdict = receive(state, 10, 0, MacA, MacB);
    CHECK(verdict.action == SwitchAction::Forwarded);
    CHECK(verdict.out_ports == std::vector<std::uint32_t>{2});
}

TEST_CASE("broadcast and multicast are flooded even from a known source", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 0, MacA, BroadcastMac);
    CHECK(receive(state, 1, 0, MacA, BroadcastMac).action == SwitchAction::Flooded);
    const SwitchVerdict group = receive(state, 2, 0, MacA, SomeGroup);
    CHECK(group.action == SwitchAction::Flooded);
    CHECK(group.out_ports == std::vector<std::uint32_t>{1, 2, 3});
}

TEST_CASE("flooding skips ports without a cable", "[switch]") {
    SwitchState state;
    const std::vector<std::uint32_t> connected{0, 2, 5};
    const SwitchVerdict verdict =
        switch_receive_frame(state, 0, 2, connected, frame(MacA, BroadcastMac));
    CHECK(verdict.out_ports == std::vector<std::uint32_t>{0, 5});
}

TEST_CASE("a destination behind the incoming port is filtered", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 3, MacB, BroadcastMac);
    // A and B are both behind port 3 (another switch, say).
    const SwitchVerdict verdict = receive(state, 1, 3, MacA, MacB);
    CHECK(verdict.action == SwitchAction::Filtered);
    CHECK(verdict.out_ports.empty());
    CHECK(verdict.learning == SwitchLearning::Learned);
}

TEST_CASE("an address seen on another port has moved", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 0, MacA, BroadcastMac);
    const SwitchVerdict verdict = receive(state, 7, 2, MacA, BroadcastMac);
    CHECK(verdict.learning == SwitchLearning::Moved);
    CHECK(verdict.out_ports == std::vector<std::uint32_t>{0, 1, 3});
    CHECK(state.table == std::vector<SwitchEntry>{{MacA, 2, 7}});
}

TEST_CASE("an address seen again on the same port is refreshed", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 1, MacA, BroadcastMac);
    CHECK(receive(state, 9, 1, MacA, BroadcastMac).learning == SwitchLearning::Refreshed);
    CHECK(state.table == std::vector<SwitchEntry>{{MacA, 1, 9}});
}

TEST_CASE("the table stays sorted by MAC address", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 2, MacC, BroadcastMac);
    (void)receive(state, 1, 0, MacA, BroadcastMac);
    (void)receive(state, 2, 1, MacB, BroadcastMac);
    CHECK(state.table == std::vector<SwitchEntry>{{MacA, 0, 1}, {MacB, 1, 2}, {MacC, 2, 0}});
}

TEST_CASE("a frame from a group address is dropped and teaches nothing", "[switch]") {
    SwitchState state;
    const SwitchVerdict verdict = receive(state, 0, 0, SomeGroup, MacB);
    CHECK(verdict.action == SwitchAction::DroppedInvalidSource);
    CHECK(verdict.learning == SwitchLearning::None);
    CHECK(verdict.out_ports.empty());
    CHECK(state.table.empty());
}

TEST_CASE("frames for the link itself are not forwarded", "[switch]") {
    SwitchState state;
    const SwitchVerdict stp = receive(state, 0, 0, MacA, StpGroup);
    CHECK(stp.action == SwitchAction::DroppedReserved);
    CHECK(stp.out_ports.empty());
    // The source is still learned, as on Linux.
    CHECK(stp.learning == SwitchLearning::Learned);
    CHECK(receive(state, 1, 0, MacA, LastReserved).action == SwitchAction::DroppedReserved);
    CHECK(receive(state, 2, 0, MacA, PastReserved).action == SwitchAction::Flooded);
}

TEST_CASE("a frame shorter than a header is dropped", "[switch]") {
    SwitchState state;
    const std::vector<std::uint8_t> runt(10, 0x00);
    const SwitchVerdict verdict = switch_receive_frame(state, 0, 0, FourPorts, runt);
    CHECK(verdict.action == SwitchAction::DroppedMalformed);
    CHECK(state.table.empty());
}

TEST_CASE("an entry lasts exactly the ageing time", "[switch]") {
    SwitchState learned;
    (void)receive(learned, 100, 1, MacB, BroadcastMac);
    const SimTime expiry = 100 + SwitchAgeingTime;
    CHECK(expiry_time(learned.table[0]) == expiry);

    SwitchState before = learned;
    CHECK(receive(before, expiry - 1, 0, MacA, MacB).action == SwitchAction::Forwarded);

    SwitchState at = learned;
    CHECK(receive(at, expiry, 0, MacA, MacB).action == SwitchAction::Flooded);
    // The expired entry is gone; only A remains.
    CHECK(at.table == std::vector<SwitchEntry>{{MacA, 0, expiry}});
}

TEST_CASE("an address seen again after it expired is learned anew", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 1, MacB, BroadcastMac);
    CHECK(receive(state, SwitchAgeingTime, 1, MacB, BroadcastMac).learning ==
          SwitchLearning::Learned);
}

TEST_CASE("the live entries leave out the expired ones", "[switch]") {
    SwitchState state;
    (void)receive(state, 0, 0, MacA, BroadcastMac);
    (void)receive(state, 10, 1, MacB, BroadcastMac);
    CHECK(live_entries(state, SwitchAgeingTime - 1).size() == 2);
    CHECK(live_entries(state, SwitchAgeingTime) == std::vector<SwitchEntry>{{MacB, 1, 10}});
    CHECK(live_entries(state, SwitchAgeingTime + 10).empty());
}

// --- A whole network ----------------------------------------------------------------

TEST_CASE("three hosts on a switch: only the ARP request reaches C", "[switch]") {
    const Simulation sim = ping_a_to_b();

    // The request is flooded to B and C; everything else goes between A and B.
    CHECK(frames_on(sim, 1, Direction::AToB) == 2); // A: ARP request, echo request
    CHECK(frames_on(sim, 2, Direction::BToA) == 2); // to B: the flooded request, echo request
    CHECK(frames_on(sim, 3, Direction::BToA) == 1); // to C: the flooded request only
    CHECK(frames_on(sim, 2, Direction::AToB) == 2); // B: ARP reply, echo reply
    CHECK(frames_on(sim, 1, Direction::BToA) == 2); // to A: ARP reply, echo reply
    CHECK(frames_on(sim, 3, Direction::AToB) == 0); // C says nothing
    CHECK(accepted_frame_count(sim, DeviceId{3}) == 1);

    // The ping worked.
    const std::span<const netsim::PingRun> runs =
        netsim::ping_runs(sim, DeviceId{1}).value_or(std::span<const netsim::PingRun>{});
    REQUIRE(runs.size() == 1);
    REQUIRE(runs[0].probes.size() == 1);
    CHECK(runs[0].probes[0].outcome == netsim::PingOutcome::Reply);
}

TEST_CASE("three hosts on a switch: the frames leave the switch unchanged", "[switch]") {
    const Simulation sim = ping_a_to_b();
    const std::span<const Transmission> record = transmissions(sim);
    for (const SwitchDecision& d : decisions_of(sim)) {
        for (const Transmission& t : record) {
            if (t.sender == SwitchId && t.start_time == d.time) {
                CHECK(t.frame == record[static_cast<std::size_t>(d.transmission)].frame);
            }
        }
    }
}

TEST_CASE("three hosts on a switch: the decisions explain every frame", "[switch]") {
    const Simulation sim = ping_a_to_b();
    // Record: 0 ARP request from A; 1 and 2 its copies to B and C; 3 ARP reply
    // from B; 4 its copy to A; 5 echo request; 6 to B; 7 echo reply; 8 to A.
    const std::vector<SwitchDecision> expected{
        decision(sim, 0, 0, MacA, BroadcastMac, SwitchAction::Flooded, SwitchLearning::Learned,
                 {1, 2}),
        decision(sim, 3, 1, MacB, MacA, SwitchAction::Forwarded, SwitchLearning::Learned, {0}),
        decision(sim, 5, 0, MacA, MacB, SwitchAction::Forwarded, SwitchLearning::Refreshed, {1}),
        decision(sim, 7, 1, MacB, MacA, SwitchAction::Forwarded, SwitchLearning::Refreshed, {0}),
    };
    CHECK(decisions_of(sim) == expected);
    CHECK(transmissions(sim).size() == 9);
}

TEST_CASE("three hosts on a switch: each frame the switch sent names its decision", "[switch]") {
    const Simulation sim = ping_a_to_b();
    // Same record as above: hosts sent 0, 3, 5 and 7; the switch sent the rest.
    std::vector<std::optional<std::uint64_t>> decisions;
    for (const Transmission& t : transmissions(sim)) {
        decisions.push_back(t.decision);
    }
    const std::vector<std::optional<std::uint64_t>> expected{
        std::nullopt, 0, 0, std::nullopt, 1, std::nullopt, 2, std::nullopt, 3,
    };
    CHECK(decisions == expected);
}

TEST_CASE("a queued copy keeps its decision", "[switch]") {
    // A sends two frames back to back to C, which the switch does not know yet,
    // so it floods both. B's and C's cables are ten times slower than A's: the
    // second copy on each of them waits in the queue for the first.
    NetworkConfig config = three_hosts();
    config.links[1].speed = netsim::LinkSpeed::Mbps100;
    config.links[2].speed = netsim::LinkSpeed::Mbps100;
    Simulation sim = start(config);
    // Different sizes, so each copy can be matched with its original.
    REQUIRE(schedule_command(sim, 0, test_frame(1, MacC, 46)));
    REQUIRE(schedule_command(sim, 0, test_frame(1, MacC, 47)));
    advance_until(sim, 1 * Second, Unlimited);
    const std::span<const SwitchDecision> all = netsim::switch_decisions(sim);
    REQUIRE(all.size() == 2);
    std::size_t waited = 0;
    std::size_t copies = 0;
    for (const Transmission& t : transmissions(sim)) {
        if (t.sender != SwitchId) {
            CHECK(!t.decision.has_value());
            continue;
        }
        ++copies;
        REQUIRE(t.decision.has_value());
        const SwitchDecision& d = all[static_cast<std::size_t>(t.decision.value_or(0))];
        CHECK(t.frame == transmissions(sim)[static_cast<std::size_t>(d.transmission)].frame);
        CHECK(std::ranges::find(d.out_ports, t.interface_index) != d.out_ports.end());
        if (t.start_time > d.time) {
            ++waited;
        }
    }
    CHECK(copies == 4);
    CHECK(waited == 2);
}

TEST_CASE("three hosts on a switch: the table holds A and B", "[switch]") {
    const Simulation sim = ping_a_to_b();
    const std::span<const Transmission> record = transmissions(sim);
    // Each was last seen when its echo message arrived at the switch.
    const std::vector<SwitchEntry> expected{
        {MacA, 0, record[5].arrival_time.value_or(0)},
        {MacB, 1, record[7].arrival_time.value_or(0)},
    };
    CHECK(table_of(sim, SwitchId) == expected);
}

TEST_CASE("a frame to its own sender's address is filtered", "[switch]") {
    Simulation sim = start(three_hosts());
    // The switch learns A on port 0 first, then finds A behind that same port.
    REQUIRE(schedule_command(sim, 0, test_frame(1, MacA, 10)));
    advance_until(sim, 1 * Millisecond, Unlimited);
    const std::vector<SwitchDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 1);
    CHECK(decisions[0].action == SwitchAction::Filtered);
    CHECK(transmissions(sim).size() == 1);
}

TEST_CASE("a switch forgets an address after the ageing time", "[switch]") {
    const Simulation sim = ping_a_to_b();
    const std::vector<SwitchEntry> table = table_of(sim, SwitchId);
    REQUIRE(table.size() == 2);
    const SimTime b_expires = expiry_time(table[1]);

    // A frame from A to B that reaches the switch 1 ns before B's entry
    // expires is forwarded; one that reaches it at the expiry is flooded.
    Simulation before = sim;
    REQUIRE(schedule_command(before, b_expires - SmallFrameDelay - 1, test_frame(1, MacB, 10)));
    advance_until(before, b_expires + Second, Unlimited);
    CHECK(decisions_of(before).back().action == SwitchAction::Forwarded);

    Simulation at = sim;
    REQUIRE(schedule_command(at, b_expires - SmallFrameDelay, test_frame(1, MacB, 10)));
    advance_until(at, b_expires + Second, Unlimited);
    CHECK(decisions_of(at).back().action == SwitchAction::Flooded);
    CHECK(decisions_of(at).back().out_ports == std::vector<std::uint32_t>{1, 2});

    // With nothing sent, the table is empty once both entries have expired.
    Simulation idle = sim;
    advance_until(idle, b_expires, Unlimited);
    CHECK(table_of(idle, SwitchId).empty());
}

TEST_CASE("two switches: hosts beyond the uplink are learned behind it", "[switch]") {
    // A on switch 4 (port 0); B and C on switch 5 (ports 0 and 1); switch 4
    // port 1 joined to switch 5 port 2.
    NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA));
    config.devices.push_back(host(2, "b", MacB, IpB));
    config.devices.push_back(host(3, "c", MacC, IpC));
    config.devices.push_back(a_switch(4, "near", 2));
    config.devices.push_back(a_switch(5, "far", 3));
    config.links.push_back(cable(1, 1, 0, 4, 0));
    config.links.push_back(cable(2, 2, 0, 5, 0));
    config.links.push_back(cable(3, 3, 0, 5, 1));
    config.links.push_back(cable(4, 4, 1, 5, 2));
    Simulation sim = start(config);

    // C broadcasts a long frame: both switches learn C, the near one behind
    // its uplink (port 1).
    constexpr std::size_t LongPayload = 1000;
    REQUIRE(schedule_command(sim, 0, test_frame(3, BroadcastMac, LongPayload)));
    advance_until(sim, 1 * Millisecond, Unlimited);
    const std::vector<SwitchEntry> near = table_of(sim, DeviceId{4});
    const std::vector<SwitchEntry> far = table_of(sim, DeviceId{5});
    REQUIRE(near.size() == 1);
    REQUIRE(far.size() == 1);
    CHECK(near[0].mac == MacC);
    CHECK(near[0].port == 1);
    CHECK(far[0].port == 1);
    CHECK(accepted_frame_count(sim, DeviceId{1}) == 1);

    // The far switch learned C first; the near one a long frame later. B sends
    // a short frame to C that reaches the far switch just as its entry
    // expires: it floods it, also up to the near switch, which still knows C
    // is behind the uplink and filters it.
    const SimTime far_expires = expiry_time(far[0]);
    REQUIRE(far_expires < expiry_time(near[0]));
    REQUIRE(schedule_command(sim, far_expires - SmallFrameDelay, test_frame(2, MacC, 10)));
    advance_until(sim, far_expires + Second, Unlimited);
    const std::vector<SwitchDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() >= 2);
    const SwitchDecision& at_far = decisions[decisions.size() - 2];
    const SwitchDecision& at_near = decisions.back();
    CHECK(at_far.device == DeviceId{5});
    CHECK(at_far.action == SwitchAction::Flooded);
    CHECK(at_near.device == DeviceId{4});
    CHECK(at_near.action == SwitchAction::Filtered);
    CHECK(accepted_frame_count(sim, DeviceId{1}) == 1); // A never saw it
}

TEST_CASE("switches send nothing of their own", "[switch]") {
    Simulation sim = start(three_hosts());
    CHECK_FALSE(schedule_command(sim, 0, test_frame(4, MacA, 10)));
    SendIpv4Packet packet;
    packet.device = SwitchId;
    packet.destination = IpA;
    CHECK_FALSE(schedule_command(sim, 0, packet));
    StartPing ping;
    ping.device = SwitchId;
    ping.destination = IpA;
    CHECK_FALSE(schedule_command(sim, 0, ping));
}

TEST_CASE("host and switch views refuse the other kind of device", "[switch]") {
    const Simulation sim = start(three_hosts());
    CHECK_FALSE(netsim::arp_cache(sim, SwitchId).has_value());
    CHECK_FALSE(netsim::host_counters(sim, SwitchId).has_value());
    CHECK_FALSE(netsim::ping_runs(sim, SwitchId).has_value());
    CHECK_FALSE(netsim::switch_table(sim, DeviceId{1}).has_value());
    CHECK_FALSE(netsim::switch_table(sim, DeviceId{99}).has_value());
    CHECK(netsim::switch_table(sim, SwitchId).has_value());
}

TEST_CASE("a switched network gives the same record twice", "[switch]") {
    const Simulation first = ping_a_to_b();
    const Simulation second = ping_a_to_b();
    const std::span<const Transmission> a = transmissions(first);
    const std::span<const Transmission> b = transmissions(second);
    CHECK(std::vector<Transmission>(a.begin(), a.end()) ==
          std::vector<Transmission>(b.begin(), b.end()));
    CHECK(decisions_of(first) == decisions_of(second));
}
