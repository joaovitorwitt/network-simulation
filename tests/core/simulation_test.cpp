#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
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
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::LinkSpeed;
using netsim::MacAddress;
using netsim::NetworkConfig;
using netsim::next_event_time;
using netsim::Result;
using netsim::schedule_command;
using netsim::SendTestFrame;
using netsim::SimTime;
using netsim::Simulation;
using netsim::step;
using netsim::Transmission;
using netsim::TransmissionOutcome;
using netsim::transmissions;

namespace {

// Far more than any test needs: advance_until never stops for the budget.
constexpr std::uint64_t Unlimited = 1'000'000;

// RFC 9542 reserves 00-00-5E-00-53-00 to -FF for documentation.
constexpr MacAddress doc_mac(std::uint8_t last) {
    return MacAddress{{0x00, 0x00, 0x5E, 0x00, 0x53, last}};
}

constexpr MacAddress Pc1Mac = doc_mac(0x01);
constexpr MacAddress Pc2Mac = doc_mac(0x02);

DeviceConfig host(std::uint32_t id, std::string name, MacAddress mac) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Host;
    device.name = std::move(name);
    device.interfaces.push_back({"eth0", mac, std::nullopt});
    return device;
}

// pc1 (device 1, end a) and pc2 (device 2, end b) joined by link 1.
NetworkConfig two_hosts(LinkSpeed speed = LinkSpeed::Mbps1000, std::uint32_t queue_capacity = 100) {
    NetworkConfig config;
    config.devices.push_back(host(1, "pc1", Pc1Mac));
    config.devices.push_back(host(2, "pc2", Pc2Mac));
    LinkConfig link;
    link.id = LinkId{1};
    link.a = {DeviceId{1}, 0};
    link.b = {DeviceId{2}, 0};
    link.speed = speed;
    link.propagation_delay = 500;
    link.queue_capacity = queue_capacity;
    config.links.push_back(link);
    return config;
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

// A test frame with a short payload, so the frame is padded to 60 bytes.
SendTestFrame send(std::uint32_t from, MacAddress to) {
    return SendTestFrame{DeviceId{from}, 0, to, {'h', 'i'}};
}

void send_at(Simulation& simulation, SimTime time, const SendTestFrame& command) {
    const Result<void> scheduled = schedule_command(simulation, time, command);
    REQUIRE(scheduled);
}

} // namespace

TEST_CASE("a 60-byte frame arrives after its transmission and propagation delays", "[simulation]") {
    struct Case {
        LinkSpeed speed;
        SimTime arrival;
    };
    // (60 + 12) bytes * 8, 80 or 800 ns per byte, plus 500 ns of cable.
    const std::array<Case, 3> cases{
        Case{LinkSpeed::Mbps1000, 576 + 500},
        Case{LinkSpeed::Mbps100, 5760 + 500},
        Case{LinkSpeed::Mbps10, 57600 + 500},
    };
    for (const Case& c : cases) {
        INFO("speed " << static_cast<int>(c.speed) << " Mb/s");
        Simulation sim = start(two_hosts(c.speed));
        send_at(sim, 0, send(1, Pc2Mac));

        CHECK(advance_until(sim, c.arrival - 1, Unlimited) == AdvanceResult::ReachedTime);
        CHECK(accepted_frame_count(sim, DeviceId{2}) == 0); // not yet whole
        CHECK(advance_until(sim, c.arrival, Unlimited) == AdvanceResult::ReachedTime);
        CHECK(accepted_frame_count(sim, DeviceId{2}) == 1);

        const std::span<const Transmission> record = transmissions(sim);
        REQUIRE(record.size() == 1);
        const Transmission& t = record[0];
        CHECK(t.number == 0);
        CHECK(t.sender == DeviceId{1});
        CHECK(t.interface_index == 0);
        CHECK(t.link == LinkId{1});
        CHECK(t.direction == Direction::AToB);
        CHECK(t.start_time == 0);
        CHECK(t.arrival_time == c.arrival);
        CHECK(t.frame.size() == 60);
        CHECK(t.outcome == TransmissionOutcome::Delivered);
    }
}

TEST_CASE("the frame on the wire is an Ethernet II test frame", "[simulation]") {
    Simulation sim = start(two_hosts());
    send_at(sim, 0, send(1, Pc2Mac));
    REQUIRE(step(sim));

    const std::vector<std::uint8_t>& frame = transmissions(sim)[0].frame;
    REQUIRE(frame.size() == 60);
    // clang-format off
    const std::vector<std::uint8_t> header = {
        0x00, 0x00, 0x5E, 0x00, 0x53, 0x02, // destination: pc2
        0x00, 0x00, 0x5E, 0x00, 0x53, 0x01, // source: pc1
        0x88, 0xB5,                         // Local Experimental Ethertype 1
        'h', 'i',                           // payload, then zeros
    };
    // clang-format on
    CHECK(std::vector<std::uint8_t>(frame.begin(), frame.begin() + 16) == header);
}

TEST_CASE("a frame that finds the sender busy waits for the interframe gap", "[simulation]") {
    Simulation sim = start(two_hosts());
    send_at(sim, 0, send(1, Pc2Mac));
    send_at(sim, 0, send(1, Pc2Mac));
    advance_until(sim, 10 * netsim::Microsecond, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 2);
    CHECK(record[0].start_time == 0);
    CHECK(record[0].arrival_time == 1076);
    // (60 + 24) bytes * 8 ns: the first frame, its framing and the gap.
    CHECK(record[1].start_time == 672);
    CHECK(record[1].arrival_time == 1748);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 2);
}

TEST_CASE("the two directions of a link do not wait for each other", "[simulation]") {
    Simulation sim = start(two_hosts());
    send_at(sim, 0, send(1, Pc2Mac));
    send_at(sim, 0, send(2, Pc1Mac));
    advance_until(sim, 10 * netsim::Microsecond, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 2);
    CHECK(record[0].direction == Direction::AToB);
    CHECK(record[1].direction == Direction::BToA);
    CHECK(record[1].sender == DeviceId{2});
    for (const Transmission& t : record) {
        CHECK(t.start_time == 0);
        CHECK(t.arrival_time == 1076);
    }
    CHECK(accepted_frame_count(sim, DeviceId{1}) == 1);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 1);
}

TEST_CASE("a frame that finds the queue full is dropped", "[simulation]") {
    Simulation sim = start(two_hosts(LinkSpeed::Mbps1000, 2));
    for (int i = 0; i < 4; ++i) {
        send_at(sim, 0, send(1, Pc2Mac));
    }

    // At time 0: the first frame is sent, two wait, the fourth is dropped.
    advance_until(sim, 0, Unlimited);
    std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 2);
    CHECK(record[0].outcome == TransmissionOutcome::Delivered);
    CHECK(record[1].outcome == TransmissionOutcome::DroppedQueueFull);
    CHECK(record[1].number == 1);
    CHECK(record[1].start_time == 0);
    CHECK(record[1].link == LinkId{1});
    CHECK_FALSE(record[1].arrival_time.has_value());
    CHECK(record[1].frame.size() == 60);

    // The two waiting frames follow, one gap apart.
    advance_until(sim, 10 * netsim::Microsecond, Unlimited);
    record = transmissions(sim);
    REQUIRE(record.size() == 4);
    CHECK(record[2].start_time == 672);
    CHECK(record[3].start_time == 1344);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 3);
}

TEST_CASE("a queue of capacity 0 drops every frame that finds the sender busy", "[simulation]") {
    Simulation sim = start(two_hosts(LinkSpeed::Mbps1000, 0));
    send_at(sim, 0, send(1, Pc2Mac));
    send_at(sim, 0, send(1, Pc2Mac));
    // The sender is free again at 672 ns. A command at exactly 672 ns would
    // still find it busy: it was scheduled before the "sender free" event, and
    // events at the same time run in the order they were scheduled.
    send_at(sim, 673, send(1, Pc2Mac));
    advance_until(sim, 10 * netsim::Microsecond, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 3);
    CHECK(record[0].outcome == TransmissionOutcome::Delivered);
    CHECK(record[1].outcome == TransmissionOutcome::DroppedQueueFull);
    CHECK(record[2].outcome == TransmissionOutcome::Delivered);
    CHECK(record[2].start_time == 673);
}

TEST_CASE("a frame sent on an interface without a cable is dropped", "[simulation]") {
    NetworkConfig config = two_hosts();
    config.devices[0].interfaces.push_back({"eth1", doc_mac(0x11), std::nullopt});
    Simulation sim = start(config);
    send_at(sim, 5, SendTestFrame{DeviceId{1}, 1, Pc2Mac, {}});
    advance_until(sim, 10, Unlimited);

    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 1);
    CHECK(record[0].outcome == TransmissionOutcome::DroppedNotConnected);
    CHECK(record[0].sender == DeviceId{1});
    CHECK(record[0].interface_index == 1);
    CHECK_FALSE(record[0].link.has_value());
    CHECK(record[0].start_time == 5);
    CHECK_FALSE(record[0].arrival_time.has_value());
}

TEST_CASE("a card accepts its own address, broadcast and multicast only", "[simulation]") {
    Simulation sim = start(two_hosts());
    send_at(sim, 0, send(1, doc_mac(0x99)));                                    // someone else
    send_at(sim, 0, send(1, BroadcastMac));                                     // everyone
    send_at(sim, 0, send(1, MacAddress{{0x01, 0x00, 0x5E, 0x00, 0x00, 0x01}})); // a group
    send_at(sim, 0, send(1, Pc2Mac));                                           // pc2 itself
    advance_until(sim, 10 * netsim::Microsecond, Unlimited);

    // All four crossed the cable...
    const std::span<const Transmission> record = transmissions(sim);
    REQUIRE(record.size() == 4);
    for (const Transmission& t : record) {
        CHECK(t.outcome == TransmissionOutcome::Delivered);
    }
    // ...but pc2 ignored the first one.
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 3);
    CHECK(accepted_frame_count(sim, DeviceId{1}) == 0);
}

TEST_CASE("the event budget stops a call, and the next call continues", "[simulation]") {
    Simulation sim = start(two_hosts());
    send_at(sim, 0, send(1, Pc2Mac));

    // Three events: the command, the arrival and the sender becoming free.
    CHECK(advance_until(sim, 10 * netsim::Microsecond, 1) == AdvanceResult::BudgetExceeded);
    CHECK(current_time(sim) == 0);
    CHECK(transmissions(sim).size() == 1);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 0);

    CHECK(advance_until(sim, 10 * netsim::Microsecond, 2) == AdvanceResult::ReachedTime);
    CHECK(current_time(sim) == 10 * netsim::Microsecond);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 1);
    CHECK_FALSE(next_event_time(sim).has_value());
}

TEST_CASE("a budget of zero processes nothing", "[simulation]") {
    Simulation sim = start(two_hosts());
    CHECK(advance_until(sim, 100, 0) == AdvanceResult::ReachedTime); // nothing to do
    CHECK(current_time(sim) == 100);
    send_at(sim, 200, send(1, Pc2Mac));
    CHECK(advance_until(sim, 300, 0) == AdvanceResult::BudgetExceeded);
    CHECK(current_time(sim) == 100);
}

TEST_CASE("step processes exactly one event", "[simulation]") {
    Simulation sim = start(two_hosts());
    CHECK_FALSE(step(sim));
    send_at(sim, 0, send(1, Pc2Mac));

    REQUIRE(step(sim)); // the command: the frame starts
    CHECK(transmissions(sim).size() == 1);
    // At 1000 Mb/s the sender is free (672 ns) before the frame arrives (1076 ns).
    CHECK(next_event_time(sim) == 672);
    REQUIRE(step(sim)); // the sender is free
    CHECK(current_time(sim) == 672);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 0);
    REQUIRE(step(sim)); // the arrival
    CHECK(current_time(sim) == 1076);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 1);
    CHECK_FALSE(step(sim));
}

namespace {

// A busy run: frames both ways, a queue that fills, and frames that are ignored.
void schedule_busy_run(Simulation& sim) {
    for (SimTime i = 0; i < 5; ++i) {
        send_at(sim, i * 100, send(1, Pc2Mac));
        send_at(sim, i * 150, send(2, i % 2 == 0 ? BroadcastMac : doc_mac(0x77)));
    }
}

} // namespace

TEST_CASE("the same commands give the same record, however time is advanced", "[simulation]") {
    const NetworkConfig config = two_hosts(LinkSpeed::Mbps100, 2);
    const SimTime end = 100 * netsim::Microsecond;

    Simulation once = start(config);
    schedule_busy_run(once);
    REQUIRE(advance_until(once, end, Unlimited) == AdvanceResult::ReachedTime);

    Simulation again = start(config);
    schedule_busy_run(again);
    REQUIRE(advance_until(again, end, Unlimited) == AdvanceResult::ReachedTime);

    Simulation small_steps = start(config);
    schedule_busy_run(small_steps);
    for (SimTime t = 0; t <= end; t += 37) {
        REQUIRE(advance_until(small_steps, t, Unlimited) == AdvanceResult::ReachedTime);
    }
    REQUIRE(advance_until(small_steps, end, Unlimited) == AdvanceResult::ReachedTime);

    Simulation tiny_budget = start(config);
    schedule_busy_run(tiny_budget);
    while (advance_until(tiny_budget, end, 1) == AdvanceResult::BudgetExceeded) {
    }

    const std::span<const Transmission> expected = transmissions(once);
    // Per direction: one frame sent, two waiting, two dropped.
    REQUIRE(expected.size() == 10);
    const auto same = [&](const Simulation& other) {
        const std::span<const Transmission> got = transmissions(other);
        return std::vector<Transmission>(got.begin(), got.end()) ==
               std::vector<Transmission>(expected.begin(), expected.end());
    };
    CHECK(same(again));
    CHECK(same(small_steps));
    CHECK(same(tiny_budget));
    CHECK(accepted_frame_count(small_steps, DeviceId{1}) ==
          accepted_frame_count(once, DeviceId{1}));
    CHECK(accepted_frame_count(small_steps, DeviceId{2}) ==
          accepted_frame_count(once, DeviceId{2}));
}

TEST_CASE("an invalid network is refused with a message", "[simulation]") {
    NetworkConfig config = two_hosts();
    config.devices[1].interfaces[0].mac = Pc1Mac; // two cards with one address
    const Result<Simulation> created = create_simulation(config);
    REQUIRE_FALSE(created);
    INFO(created.error().message);
    CHECK(created.error().message.find("the network cannot run:") == 0);
    CHECK(created.error().message.find("has the same MAC address") != std::string::npos);
}

TEST_CASE("the simulation runs a copy of the network", "[simulation]") {
    NetworkConfig config = two_hosts();
    Simulation sim = start(config);
    config.devices[1].interfaces[0].mac = doc_mac(0x42); // edited after Run
    send_at(sim, 0, send(1, Pc2Mac));
    advance_until(sim, 10 * netsim::Microsecond, Unlimited);
    CHECK(accepted_frame_count(sim, DeviceId{2}) == 1);
}

TEST_CASE("bad commands are refused", "[simulation]") {
    Simulation sim = start(two_hosts());
    advance_until(sim, 1000, Unlimited);

    CHECK_FALSE(schedule_command(sim, 999, send(1, Pc2Mac)));  // in the past
    CHECK(schedule_command(sim, 1000, send(1, Pc2Mac)));       // now is fine
    CHECK_FALSE(schedule_command(sim, 2000, send(7, Pc2Mac))); // no device 7
    CHECK_FALSE(schedule_command(sim, 2000, SendTestFrame{DeviceId{1}, 1, Pc2Mac, {}}));
    const std::vector<std::uint8_t> too_long(1501, 0);
    CHECK_FALSE(schedule_command(sim, 2000, SendTestFrame{DeviceId{1}, 0, Pc2Mac, too_long}));
    const std::vector<std::uint8_t> longest(1500, 0);
    CHECK(schedule_command(sim, 2000, SendTestFrame{DeviceId{1}, 0, Pc2Mac, longest}));
}
