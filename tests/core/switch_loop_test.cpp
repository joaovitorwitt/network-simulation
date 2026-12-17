// Switching loops: with no STP, a broadcast frame that enters a loop of
// switches is copied around it forever (Kurose and Ross, 8th ed., 6.4.3).
// These tests check that a storm runs as it would on real switches, stays
// under the control of the event budget (ADR-0009), and shows in the queue
// views (8th ed., 1.4.2).

#include <netsim/ethernet.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::accepted_frame_count;
using netsim::advance_until;
using netsim::AdvanceResult;
using netsim::BroadcastMac;
using netsim::create_simulation;
using netsim::current_time;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::Direction;
using netsim::InterfaceConfig;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::Microsecond;
using netsim::NetworkConfig;
using netsim::QueueView;
using netsim::Result;
using netsim::schedule_command;
using netsim::Second;
using netsim::SendIpv4Packet;
using netsim::SendTestFrame;
using netsim::SimTime;
using netsim::Simulation;
using netsim::SwitchDecision;
using netsim::SwitchLearning;
using netsim::Transmission;
using netsim::TransmissionOutcome;
using netsim::transmissions;

namespace {

constexpr std::uint64_t Unlimited = 10'000'000;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = make_ipv4_address(192, 0, 2, 2);

DeviceConfig host(std::uint32_t id, std::string name, MacAddress mac, Ipv4Address ip) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Host;
    device.name = std::move(name);
    InterfaceConfig eth0;
    eth0.name = "eth0";
    eth0.mac = mac;
    eth0.ipv4 = Ipv4Prefix{ip, 24};
    device.interfaces.push_back(eth0);
    return device;
}

// A switch with four ports and MAC addresses 02:00:00:00:<id>:<port>.
DeviceConfig a_switch(std::uint32_t id, std::string name) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Switch;
    device.name = std::move(name);
    for (std::uint32_t i = 0; i < 4; ++i) {
        InterfaceConfig port;
        port.name = "port" + std::to_string(i + 1);
        port.mac.bytes[0] = 0x02;
        port.mac.bytes[4] = static_cast<std::uint8_t>(id);
        port.mac.bytes[5] = static_cast<std::uint8_t>(i);
        device.interfaces.push_back(port);
    }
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

constexpr DeviceId HostId{1};
constexpr DeviceId Switch1{2};

// PC-A (device 1) on port 1 of SW-1 (link 1), and the triangle SW-1 (2),
// SW-2 (3), SW-3 (4) on links 2 to 4. Each switch has two ports in the loop,
// so each copy that arrives leaves as one copy: the broadcast circles in
// both directions forever, but does not multiply.
NetworkConfig triangle() {
    NetworkConfig config;
    config.devices.push_back(host(1, "PC-A", MacA, IpA));
    config.devices.push_back(a_switch(2, "SW-1"));
    config.devices.push_back(a_switch(3, "SW-2"));
    config.devices.push_back(a_switch(4, "SW-3"));
    config.links.push_back(cable(1, 1, 0, 2, 0));
    config.links.push_back(cable(2, 2, 1, 3, 0));
    config.links.push_back(cable(3, 3, 1, 4, 0));
    config.links.push_back(cable(4, 4, 1, 2, 2));
    return config;
}

// The triangle with a second cable between SW-1 and SW-2 (link 5). Now SW-1
// and SW-2 have three ports in loops, so a copy that arrives on one leaves as
// two: the copies multiply until the queues are full.
NetworkConfig doubled_triangle() {
    NetworkConfig config = triangle();
    config.links.push_back(cable(5, 2, 3, 3, 2));
    return config;
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

// PC-A sends a packet to 192.0.2.2, which nobody has, so it broadcasts an ARP
// request at time 0: the frame that starts the storm.
Simulation storm(const NetworkConfig& config) {
    Simulation sim = start(config);
    SendIpv4Packet send;
    send.device = HostId;
    send.destination = IpB;
    send.protocol = netsim::Ipv4ProtocolUdp;
    send.payload = {1, 2, 3};
    REQUIRE(schedule_command(sim, 0, send));
    return sim;
}

std::size_t dropped_frames(const Simulation& sim) {
    const std::span<const Transmission> record = transmissions(sim);
    return static_cast<std::size_t>(std::ranges::count_if(record, [](const Transmission& t) {
        return t.outcome == TransmissionOutcome::DroppedQueueFull;
    }));
}

std::uint32_t longest_queue(const Simulation& sim) {
    std::uint32_t longest = 0;
    for (const QueueView& queue : netsim::queue_views(sim)) {
        longest = std::max(longest, queue.waiting);
    }
    return longest;
}

std::uint64_t dropped_in_queue_views(const Simulation& sim) {
    std::uint64_t dropped = 0;
    for (const QueueView& queue : netsim::queue_views(sim)) {
        dropped += queue.dropped;
    }
    return dropped;
}

QueueView view_of(const Simulation& sim, std::uint32_t link, Direction direction) {
    return netsim::queue_view(sim, LinkId{link}, direction).value_or(QueueView{});
}

} // namespace

// --- A storm ------------------------------------------------------------------------

TEST_CASE("a loop of switches is only a warning: the network runs", "[switch][loop]") {
    const std::vector<netsim::Problem> problems = netsim::validate(triangle());
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == netsim::ProblemKind::SwitchLoop);
    CHECK(create_simulation(triangle()));
}

TEST_CASE("one broadcast circles a triangle of switches forever", "[switch][loop]") {
    Simulation sim = storm(triangle());
    advance_until(sim, 100 * Microsecond, Unlimited);
    const std::size_t after_100_us = transmissions(sim).size();
    const std::uint64_t pc_a_heard = accepted_frame_count(sim, HostId).value_or(0);
    advance_until(sim, 200 * Microsecond, Unlimited);

    // The frames keep coming, long after PC-A sent its one request: every
    // lap adds one copy in each direction of each link of the loop, and one
    // more copy to PC-A, which hears its own request again and again.
    CHECK(transmissions(sim).size() > after_100_us + (after_100_us / 2));
    CHECK(accepted_frame_count(sim, HostId).value_or(0) > pc_a_heard);
    // But nothing multiplies, so no queue ever forms.
    CHECK(longest_queue(sim) == 0);
    CHECK(dropped_frames(sim) == 0);
    // Every frame is the same ARP request.
    for (const Transmission& t : transmissions(sim)) {
        CHECK(t.frame == transmissions(sim)[0].frame);
    }
    // SW-1 sees PC-A's address come in on port 1, then on the ports of the
    // loop, and moves it back and forth (the table "flaps").
    const std::span<const SwitchDecision> decisions = netsim::switch_decisions(sim);
    CHECK(std::ranges::any_of(decisions, [](const SwitchDecision& d) {
        return d.device == Switch1 && d.source == MacA && d.learning == SwitchLearning::Moved;
    }));
}

TEST_CASE("with a doubled cable the copies multiply until frames are dropped",
          "[switch][loop]") {
    Simulation sim = storm(doubled_triangle());
    advance_until(sim, 10 * Microsecond, Unlimited);
    const std::size_t after_10_us = transmissions(sim).size();
    CHECK(dropped_frames(sim) == 0); // not yet
    advance_until(sim, 100 * Microsecond, Unlimited);

    // Ten times longer, more than ten times the frames.
    CHECK(transmissions(sim).size() > 10 * after_10_us);
    // Some queue is full, and what found it full was dropped. The queue views
    // count the same drops as the record.
    CHECK(longest_queue(sim) == netsim::DefaultQueueCapacity);
    CHECK(dropped_frames(sim) > 0);
    CHECK(dropped_in_queue_views(sim) == dropped_frames(sim));
    // Every frame on the wire is still PC-A's one broadcast.
    for (const Transmission& t : transmissions(sim)) {
        CHECK(netsim::parse_ethernet_frame(t.frame).value().header.destination == BroadcastMac);
    }
}

TEST_CASE("the event budget holds a storm, and the run can go on", "[switch][loop]") {
    Simulation sim = storm(doubled_triangle());
    // A whole second of storm is far more than 10 000 events: the call stops
    // before it gets there.
    CHECK(advance_until(sim, 1 * Second, 10'000) == AdvanceResult::BudgetExceeded);
    const std::size_t first_record = transmissions(sim).size();
    const SimTime first_time = current_time(sim);
    CHECK(first_time < 1 * Second);
    CHECK(first_record > 0);

    // Called again, it goes on from where it stopped, and stops again.
    CHECK(advance_until(sim, 1 * Second, 10'000) == AdvanceResult::BudgetExceeded);
    CHECK(transmissions(sim).size() > first_record);
    CHECK(current_time(sim) > first_time);
    CHECK(current_time(sim) < 1 * Second);
}

TEST_CASE("a storm gives the same record twice", "[switch][loop]") {
    const auto run = [] {
        Simulation sim = storm(doubled_triangle());
        advance_until(sim, 200 * Microsecond, Unlimited);
        return sim;
    };
    const Simulation first = run();
    const Simulation second = run();
    REQUIRE(dropped_frames(first) > 0);
    const std::span<const Transmission> a = transmissions(first);
    const std::span<const Transmission> b = transmissions(second);
    CHECK(std::vector<Transmission>(a.begin(), a.end()) ==
          std::vector<Transmission>(b.begin(), b.end()));
    const std::span<const SwitchDecision> c = netsim::switch_decisions(first);
    const std::span<const SwitchDecision> d = netsim::switch_decisions(second);
    CHECK(std::vector<SwitchDecision>(c.begin(), c.end()) ==
          std::vector<SwitchDecision>(d.begin(), d.end()));
    CHECK(netsim::queue_views(first) == netsim::queue_views(second));
}

// --- The queue view -----------------------------------------------------------------

namespace {

// PC-A and PC-B on one cable (link 1, A is end a) whose queue holds one frame.
Simulation one_frame_queue() {
    NetworkConfig config;
    config.devices.push_back(host(1, "PC-A", MacA, IpA));
    config.devices.push_back(host(2, "PC-B", MacB, IpB));
    LinkConfig link = cable(1, 1, 0, 2, 0);
    link.queue_capacity = 1;
    config.links.push_back(link);
    return start(config);
}

SendTestFrame test_frame() {
    SendTestFrame send;
    send.device = HostId;
    send.destination = MacB;
    send.payload = {'h', 'i'};
    return send;
}

QueueView expected(bool sending, std::uint32_t waiting, std::uint64_t dropped) {
    QueueView view;
    view.link = LinkId{1};
    view.direction = Direction::AToB;
    view.sender = HostId;
    view.sender_interface = 0;
    view.sending = sending;
    view.waiting = waiting;
    view.capacity = 1;
    view.dropped = dropped;
    return view;
}

} // namespace

TEST_CASE("a queue of one: what waits and what is dropped, step by step", "[queue]") {
    Simulation sim = one_frame_queue();
    // Three frames at the same instant, on a link that sends one at a time.
    for (int i = 0; i < 3; ++i) {
        REQUIRE(schedule_command(sim, 0, test_frame()));
    }
    CHECK(view_of(sim, 1, Direction::AToB) == expected(false, 0, 0));

    // A padded test frame is 60 bytes: the sender is busy for (60 + 24) * 8 =
    // 672 ns, and the frame arrives (60 + 12) * 8 + 500 = 1076 ns after it
    // starts (simulation.hpp).
    REQUIRE(netsim::step(sim)); // 0 ns: the first frame goes on the wire
    CHECK(view_of(sim, 1, Direction::AToB) == expected(true, 0, 0));
    REQUIRE(netsim::step(sim)); // 0 ns: the second finds it busy and waits
    CHECK(view_of(sim, 1, Direction::AToB) == expected(true, 1, 0));
    REQUIRE(netsim::step(sim)); // 0 ns: the third finds the queue full
    CHECK(view_of(sim, 1, Direction::AToB) == expected(true, 1, 1));
    CHECK(transmissions(sim).back().outcome == TransmissionOutcome::DroppedQueueFull);

    REQUIRE(netsim::step(sim)); // 672 ns: the sender is free; the second frame starts
    CHECK(current_time(sim) == 672);
    CHECK(view_of(sim, 1, Direction::AToB) == expected(true, 0, 1));
    REQUIRE(netsim::step(sim)); // 1076 ns: the first frame reaches PC-B
    CHECK(current_time(sim) == 1076);
    CHECK(view_of(sim, 1, Direction::AToB) == expected(true, 0, 1));
    REQUIRE(netsim::step(sim)); // 1344 ns: the sender is free and the queue empty
    CHECK(current_time(sim) == 1344);
    CHECK(view_of(sim, 1, Direction::AToB) == expected(false, 0, 1));

    // The other direction saw nothing.
    QueueView quiet = expected(false, 0, 0);
    quiet.direction = Direction::BToA;
    quiet.sender = DeviceId{2};
    CHECK(view_of(sim, 1, Direction::BToA) == quiet);
}

TEST_CASE("the queue views list every direction of every link in order", "[queue]") {
    const Simulation sim = start(triangle());
    const std::vector<QueueView> views = netsim::queue_views(sim);
    REQUIRE(views.size() == 8);
    for (std::size_t i = 0; i < views.size(); ++i) {
        CHECK(views[i].link == LinkId{static_cast<std::uint32_t>((i / 2) + 1)});
        CHECK(views[i].direction == (i % 2 == 0 ? Direction::AToB : Direction::BToA));
        CHECK(views[i].capacity == netsim::DefaultQueueCapacity);
    }
    CHECK(views[0].sender == HostId); // link 1, PC-A to SW-1
    CHECK(views[1].sender == Switch1);
    CHECK_FALSE(netsim::queue_view(sim, LinkId{99}, Direction::AToB).has_value());
}
