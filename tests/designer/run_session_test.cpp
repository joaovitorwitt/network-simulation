#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "canvas_view.hpp"
#include "run_session.hpp"

using Catch::Matchers::WithinAbs;
using netsim::DeviceId;
using netsim::Microsecond;
using netsim::Nanosecond;
using netsim::Problem;
using netsim::SimTime;
using netsim::Transmission;
using netsim::TransmissionOutcome;
using netsim::designer::RealSecond;
using netsim::designer::RunSession;
using netsim::designer::UpdateOutcome;
namespace design = netsim::design;
namespace designer = netsim::designer;

namespace {

// PC-1 and PC-2, joined by a default cable (1000 Mb/s, 500 ns of propagation).
struct TwoHosts {
    design::Document doc;
    DeviceId pc1;
    DeviceId pc2;
};

TwoHosts make_two_hosts() {
    TwoHosts net;
    net.pc1 = design::add_host(net.doc, {0.0f, 0.0f});
    net.pc2 = design::add_host(net.doc, {200.0f, 0.0f});
    REQUIRE(design::connect(net.doc, net.pc1, net.pc2));
    return net;
}

RunSession start(const design::Document& doc) {
    std::vector<Problem> problems;
    std::optional<RunSession> run = designer::start_run(doc, problems);
    REQUIRE(run.has_value());
    // value_or keeps clang-tidy sure the optional is checked; REQUIRE stops
    // the test before the fallback could be used.
    return std::move(run).value_or(RunSession{});
}

// The test frame's payload ("Test frame from PC-1 to PC-2", 28 bytes) is
// padded to 46, so the frame is 60 bytes: (60 + 12) bytes of 8 ns, then 500 ns
// on the cable.
constexpr SimTime TestFrameArrival = (Nanosecond * (60 + 12) * 8) + (500 * Nanosecond);

} // namespace

TEST_CASE("a run starts at time zero, not paused, at the default speed", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    const RunSession run = start(net.doc);

    CHECK(netsim::current_time(run.simulation) == 0);
    CHECK(netsim::transmissions(run.simulation).empty());
    CHECK_FALSE(run.paused);
    CHECK(run.speed == designer::DefaultSpeed);
    CHECK(run.speed == Microsecond);
}

TEST_CASE("60 updates adding up to one second advance exactly 1000 ns at 1 us/s",
          "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);

    // 1 s / 60 is not a whole number of nanoseconds: 40 frames of 16'666'667
    // and 20 of 16'666'666 add up to exactly 1'000'000'000.
    std::uint64_t total = 0;
    for (int i = 0; i < 60; ++i) {
        const designer::RealNanoseconds frame = (i < 40) ? 16'666'667 : 16'666'666;
        total += frame;
        CHECK(designer::update_run(run, frame) == UpdateOutcome::Advanced);
    }
    REQUIRE(total == RealSecond);
    CHECK(netsim::current_time(run.simulation) == 1000 * Nanosecond);
    CHECK(run.remainder == 0);
}

TEST_CASE("one update uses at most 100 ms of real time", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);

    // Five seconds count as 100 ms: 100 ns at 1 us/s.
    CHECK(designer::update_run(run, 5 * RealSecond) == UpdateOutcome::Advanced);
    CHECK(netsim::current_time(run.simulation) == 100 * Nanosecond);
}

TEST_CASE("the speed scales simulated time", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);
    run.speed = designer::MaxSpeed; // real time

    CHECK(designer::update_run(run, designer::MaxRealStep) == UpdateOutcome::Advanced);
    CHECK(netsim::current_time(run.simulation) == designer::MaxRealStep);
}

TEST_CASE("pausing stops the clock", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);
    REQUIRE(designer::update_run(run, RealSecond / 10) == UpdateOutcome::Advanced);
    const SimTime before = netsim::current_time(run.simulation);

    run.paused = true;
    CHECK(designer::update_run(run, RealSecond / 10) == UpdateOutcome::Paused);
    CHECK(netsim::current_time(run.simulation) == before);

    run.paused = false;
    CHECK(designer::update_run(run, RealSecond / 10) == UpdateOutcome::Advanced);
    CHECK(netsim::current_time(run.simulation) == before + (100 * Nanosecond));
}

TEST_CASE("stop and run again starts from zero, and the design is unchanged", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    const design::Document before = net.doc;
    {
        RunSession run = start(net.doc);
        REQUIRE(designer::send_test_frame(run, net.pc1, net.pc2));
        run.speed = designer::MaxSpeed;
        REQUIRE(designer::update_run(run, RealSecond) == UpdateOutcome::Advanced);
        REQUIRE(netsim::transmissions(run.simulation).size() == 1);
    } // Stop: the session is gone.

    const RunSession again = start(net.doc);
    CHECK(netsim::current_time(again.simulation) == 0);
    CHECK(netsim::transmissions(again.simulation).empty());
    CHECK(net.doc == before);
}

TEST_CASE("a design with errors does not run, and names what to select", "[designer][run]") {
    TwoHosts net = make_two_hosts();
    net.doc.network.devices[1].name = ""; // PC-2 has no name: an error

    std::vector<Problem> problems;
    const std::optional<RunSession> run = designer::start_run(net.doc, problems);
    CHECK_FALSE(run.has_value());
    REQUIRE_FALSE(problems.empty());
    CHECK(netsim::has_errors(problems));
    CHECK(designer::first_error_item(problems) == designer::device_item(net.pc2));
}

TEST_CASE("the first error names the item, warnings do not", "[designer][run]") {
    // A warning on a device, then an error on a link, then one on a device.
    std::vector<Problem> problems(3);
    problems[0].severity = netsim::Severity::Warning;
    problems[0].device = DeviceId{1};
    problems[1].link = netsim::LinkId{7};
    problems[2].device = DeviceId{2};
    CHECK(designer::first_error_item(problems) == designer::link_item(netsim::LinkId{7}));
    CHECK(designer::first_error_item(std::span<const Problem>{}) == designer::Item{});
}

TEST_CASE("a frame's position: 0 at its start, 1 at its arrival, hidden outside",
          "[designer][run]") {
    Transmission transmission;
    transmission.link = netsim::LinkId{1};
    transmission.start_time = 1000;
    transmission.arrival_time = 2000;

    CHECK_FALSE(designer::frame_progress(transmission, 999).has_value());
    CHECK(designer::frame_progress(transmission, 1000) == 0.0f);
    REQUIRE(designer::frame_progress(transmission, 1500).has_value());
    CHECK_THAT(static_cast<double>(designer::frame_progress(transmission, 1500).value_or(-1.0f)),
               WithinAbs(0.5, 1e-6));
    CHECK(designer::frame_progress(transmission, 2000) == 1.0f);
    CHECK_FALSE(designer::frame_progress(transmission, 2001).has_value());

    // A dropped frame never was on a cable.
    transmission.outcome = TransmissionOutcome::DroppedQueueFull;
    transmission.arrival_time.reset();
    CHECK_FALSE(designer::frame_progress(transmission, 1500).has_value());
}

TEST_CASE("a test frame crosses the cable and arrives", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);
    run.speed = 100 * Nanosecond; // 1 ns of the run per 10 ms
    REQUIRE(designer::send_test_frame(run, net.pc1, net.pc2));

    // 100 ms: 10 ns. The frame left at 0 and is on the cable.
    REQUIRE(designer::update_run(run, RealSecond / 10) == UpdateOutcome::Advanced);
    const std::vector<designer::FrameInFlight> flying = designer::frames_in_flight(run);
    REQUIRE(flying.size() == 1);
    CHECK(flying[0].transmission == 0);
    CHECK(flying[0].link == net.doc.network.links[0].id);
    CHECK(flying[0].direction == netsim::Direction::AToB);
    CHECK(flying[0].progress > 0.0f);
    CHECK(flying[0].progress < 1.0f);

    const std::span<const Transmission> record = netsim::transmissions(run.simulation);
    REQUIRE(record.size() == 1);
    CHECK(record[0].frame.size() == 60);
    CHECK(record[0].arrival_time == TestFrameArrival);
    CHECK(designer::receiver(run.simulation, record[0]) == net.pc2);
    CHECK(std::string{designer::outcome_text(record[0], 10)} == "In flight");

    // Real time, one more second: the frame has arrived and PC-2 took it.
    run.speed = designer::MaxSpeed;
    REQUIRE(designer::update_run(run, RealSecond) == UpdateOutcome::Advanced);
    CHECK(designer::frames_in_flight(run).empty());
    CHECK(run.first_unfinished == 1);
    CHECK(netsim::accepted_frame_count(run.simulation, net.pc2) == 1);
    CHECK(std::string{designer::outcome_text(netsim::transmissions(run.simulation)[0],
                                             netsim::current_time(run.simulation))} == "Delivered");
}

TEST_CASE("a frame from an unconnected host is dropped and never flies", "[designer][run]") {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 0.0f});
    RunSession run = start(doc);
    REQUIRE(designer::send_test_frame(run, pc1, pc2));
    REQUIRE(designer::update_run(run, RealSecond / 10) == UpdateOutcome::Advanced);

    const std::span<const Transmission> record = netsim::transmissions(run.simulation);
    REQUIRE(record.size() == 1);
    CHECK(record[0].outcome == TransmissionOutcome::DroppedNotConnected);
    CHECK(std::string{designer::outcome_text(record[0], 0)} == "Dropped: no cable");
    CHECK_FALSE(designer::receiver(run.simulation, record[0]).has_value());
    CHECK(designer::frames_in_flight(run).empty());
    CHECK(run.first_unfinished == 1);
}

TEST_CASE("step runs exactly one event and pauses", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);
    REQUIRE(designer::send_test_frame(run, net.pc1, net.pc2));

    // Event 1: the frame starts at time 0.
    CHECK(designer::step_run(run));
    CHECK(run.paused);
    CHECK(netsim::transmissions(run.simulation).size() == 1);
    CHECK(netsim::current_time(run.simulation) == 0);
    // Event 2: the sender is free again after (60 + 24) byte times.
    CHECK(designer::step_run(run));
    CHECK(netsim::current_time(run.simulation) == Nanosecond * (60 + 24) * 8);
    // Event 3: the last bit reaches PC-2.
    CHECK(designer::step_run(run));
    CHECK(netsim::current_time(run.simulation) == TestFrameArrival);
    CHECK_FALSE(designer::step_run(run)); // nothing left
}

TEST_CASE("too many events in one frame pause the run", "[designer][run]") {
    const TwoHosts net = make_two_hosts();
    RunSession run = start(net.doc);
    for (std::uint64_t i = 0; i <= designer::EventBudgetPerFrame; ++i) {
        REQUIRE(designer::send_test_frame(run, net.pc1, net.pc2));
    }
    CHECK(designer::update_run(run, RealSecond / 60) == UpdateOutcome::BudgetExceeded);
    CHECK(run.paused);
}

TEST_CASE("speed steps go from 100 ns/s to real time, about doubling", "[designer][run]") {
    const std::span<const SimTime> steps = designer::speed_steps();
    REQUIRE(steps.size() == 22);
    CHECK(steps.front() == 100);
    CHECK(steps.back() == designer::MaxSpeed);
    for (std::size_t i = 1; i < steps.size(); ++i) {
        CHECK(steps[i] > steps[i - 1]);
    }
    CHECK(steps[designer::speed_step_index(designer::DefaultSpeed)] == designer::DefaultSpeed);
    CHECK(designer::speed_step_index(1) == 0);
    CHECK(designer::speed_step_index(designer::MaxSpeed) == steps.size() - 1);
}

TEST_CASE("speeds are formatted for people", "[designer][run]") {
    CHECK(designer::format_speed(100) == "100 ns/s");
    CHECK(designer::format_speed(Microsecond) == "1 us/s");
    CHECK(designer::format_speed(500 * Microsecond) == "500 us/s");
    CHECK(designer::format_speed(2 * netsim::Millisecond) == "2 ms/s");
    CHECK(designer::format_speed(designer::MaxSpeed) == "real time");
}

namespace {

// make_two_hosts, with PC-1 at 192.168.1.10/24 and PC-2 at 192.168.1.20/24.
TwoHosts make_addressed_hosts() {
    TwoHosts net = make_two_hosts();
    const netsim::Ipv4Prefix pc1{netsim::make_ipv4_address(192, 168, 1, 10), 24};
    const netsim::Ipv4Prefix pc2{netsim::make_ipv4_address(192, 168, 1, 20), 24};
    REQUIRE(design::set_interface_ipv4(net.doc, net.pc1, 0, pc1));
    REQUIRE(design::set_interface_ipv4(net.doc, net.pc2, 0, pc2));
    return net;
}

} // namespace

TEST_CASE("run to the next frame stops exactly where a frame starts", "[designer][run]") {
    using netsim::designer::NextFrameOutcome;
    const TwoHosts net = make_addressed_hosts();
    RunSession run = start(net.doc);

    SECTION("at once if none is coming") {
        CHECK(designer::run_to_next_frame(run) == NextFrameOutcome::NoneComing);
        CHECK(netsim::current_time(run.simulation) == 0);
        CHECK(run.paused);
    }
    SECTION("through a whole ping, one frame at a time") {
        REQUIRE(designer::start_ping(run, net.pc1, "192.168.1.20"));
        // ARP request and reply, then 4 echo requests and 4 replies.
        for (std::size_t frame = 1; frame <= 10; ++frame) {
            INFO("frame " << frame);
            REQUIRE(designer::run_to_next_frame(run) == NextFrameOutcome::Reached);
            const std::span<const Transmission> sent = netsim::transmissions(run.simulation);
            REQUIRE(sent.size() == frame);
            CHECK(netsim::current_time(run.simulation) == sent.back().start_time);
        }
        // The requests leave one second apart: the 4th at 3 s, plus the time
        // ARP took before the first.
        CHECK(netsim::current_time(run.simulation) > 3 * netsim::Second);

        // Only timers are left (the ARP entries expire in a minute): no frame
        // is coming, and the run does not move.
        const SimTime now = netsim::current_time(run.simulation);
        CHECK(designer::run_to_next_frame(run) == NextFrameOutcome::NoneComing);
        CHECK(netsim::current_time(run.simulation) == now);
        CHECK(netsim::transmissions(run.simulation).size() == 10);
        CHECK(netsim::next_event_time(run.simulation).has_value());
    }
}

TEST_CASE("a ping started in the editor prints like Linux's ping", "[designer][run]") {
    const TwoHosts net = make_addressed_hosts();
    RunSession run = start(net.doc);

    CHECK(designer::host_address_text(run.simulation.config, net.pc2) == "192.168.1.20");
    CHECK(designer::ping_terminal(run, net.pc1).empty());

    REQUIRE(designer::start_ping(run, net.pc1, "192.168.1.20"));
    while (designer::run_to_next_frame(run) == designer::NextFrameOutcome::Reached) {
    }
    // The last reply is on its way: let it arrive.
    netsim::advance_until(run.simulation, netsim::current_time(run.simulation) + (10 * Microsecond),
                          1000);

    const std::string text = designer::ping_terminal(run, net.pc1);
    INFO(text);
    CHECK(text.starts_with("$ ping -c 4 192.168.1.20\n"
                           "PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.\n"
                           "64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time="));
    CHECK(text.find("4 packets transmitted, 4 received, 0% packet loss") != std::string::npos);
}

TEST_CASE("a ping to a wrong address ends with an understandable result", "[designer][run]") {
    const TwoHosts net = make_addressed_hosts();
    RunSession run = start(net.doc);

    SECTION("an address nobody has") {
        REQUIRE(designer::start_ping(run, net.pc1, "192.168.1.30"));
        netsim::advance_until(run.simulation, 20 * netsim::Second, 100'000);
        const std::string text = designer::ping_terminal(run, net.pc1);
        INFO(text);
        CHECK(text.find("From 192.168.1.10 icmp_seq=1 Destination Host Unreachable") !=
              std::string::npos);
        CHECK(text.find("4 packets transmitted, 0 received, +4 errors, 100% packet loss") !=
              std::string::npos);
    }
    SECTION("an address on another subnet, with no gateway") {
        REQUIRE(designer::start_ping(run, net.pc1, "10.0.0.1"));
        netsim::advance_until(run.simulation, 20 * netsim::Second, 100'000);
        CHECK(designer::ping_terminal(run, net.pc1).find("Network is unreachable") !=
              std::string::npos);
    }
    SECTION("a text that is not an address") {
        const netsim::Result<void> started = designer::start_ping(run, net.pc1, "192.168.1");
        REQUIRE_FALSE(started);
        CHECK(started.error().message.starts_with("invalid IPv4 address \"192.168.1\""));
        CHECK(netsim::next_event_time(run.simulation) == std::nullopt);
    }
}

TEST_CASE("frames are numbered from 1, as in Wireshark", "[run_session]") {
    netsim::Transmission transmission;
    transmission.number = 0;
    CHECK(designer::frame_number(transmission) == 1);
    transmission.number = 41;
    CHECK(designer::frame_number(transmission) == 42);
}

// --- Switches -------------------------------------------------------------------

namespace {

// PC-1 to PC-3 (192.0.2.1 to .3/24) on ports 1 to 3 of SW-1 (device 4).
design::Document three_hosts_on_a_switch() {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 0.0f});
    const DeviceId pc3 = design::add_host(doc, {400.0f, 0.0f});
    const DeviceId sw = design::add_switch(doc, {200.0f, 200.0f});
    const std::array<DeviceId, 3> hosts{pc1, pc2, pc3};
    for (std::uint32_t i = 0; i < hosts.size(); ++i) {
        const auto last = static_cast<std::uint8_t>(i + 1);
        const netsim::Ipv4Prefix prefix{netsim::make_ipv4_address(192, 0, 2, last), 24};
        REQUIRE(design::set_interface_ipv4(doc, hosts.at(i), 0, prefix));
        REQUIRE(design::connect(doc, netsim::LinkEndpoint{hosts.at(i), 0},
                                netsim::LinkEndpoint{sw, i}));
    }
    return doc;
}

} // namespace

TEST_CASE("frames a switch flooded are told apart from the others", "[designer][run][switch]") {
    RunSession run = start(three_hosts_on_a_switch());
    REQUIRE(designer::start_ping(run, DeviceId{1}, "192.0.2.2"));
    netsim::advance_until(run.simulation, 500 * netsim::Millisecond, 100'000);

    // 0 ARP request from PC-1; 1 and 2 its copies to PC-2 and PC-3; 3 the reply
    // from PC-2; 4 its copy to PC-1; then the echo request and reply.
    const std::span<const Transmission> record = netsim::transmissions(run.simulation);
    REQUIRE(record.size() == 9);
    std::vector<designer::FrameKind> kinds;
    for (const Transmission& t : record) {
        kinds.push_back(designer::frame_kind(run.simulation, t));
    }
    using enum designer::FrameKind;
    const std::vector<designer::FrameKind> expected{
        Sent, Flooded, Flooded, Sent, Forwarded, Sent, Forwarded, Sent, Forwarded,
    };
    CHECK(kinds == expected);

    CHECK(designer::frame_reason(run.simulation, record[0]).empty());
    CHECK(designer::frame_reason(run.simulation, record[2]) ==
          "SW-1 floods every broadcast frame: sent out of port2 and port3");
    CHECK(designer::frame_reason(run.simulation, record[4]) ==
          "SW-1 knows 02:00:00:00:01:00 is behind port1: forwarded there only");
}

TEST_CASE("a switch's decisions in one line each", "[designer][run][switch]") {
    const design::Document doc = three_hosts_on_a_switch();
    netsim::SwitchDecision decision;
    decision.device = DeviceId{4};
    decision.in_port = 0;
    decision.source = design::interface_mac(DeviceId{1}, 0);
    decision.destination = design::interface_mac(DeviceId{2}, 0);
    decision.action = netsim::SwitchAction::Flooded;
    decision.out_ports = {1, 2, 3};
    CHECK(designer::switch_decision_text(doc.network, decision) ==
          "SW-1 does not know 02:00:00:00:02:00: flooded out of port2, port3 and port4");

    decision.out_ports.clear();
    CHECK(designer::switch_decision_text(doc.network, decision) ==
          "SW-1 does not know 02:00:00:00:02:00: flooded, but no other port has a cable");

    decision.action = netsim::SwitchAction::Filtered;
    CHECK(designer::switch_decision_text(doc.network, decision) ==
          "SW-1 knows 02:00:00:00:02:00 is behind port1, where the frame came from: filtered "
          "(dropped)");

    decision.action = netsim::SwitchAction::Flooded;
    decision.destination = netsim::MacAddress{{0x01, 0x00, 0x5E, 0x00, 0x00, 0x01}};
    decision.out_ports = {1};
    CHECK(designer::switch_decision_text(doc.network, decision) ==
          "SW-1 floods every multicast frame (01:00:5e:00:00:01): flooded out of port2");
}

// --- Routers --------------------------------------------------------------------

namespace {

// PC-1 (192.0.2.1) - R-1 - R-2 - 198.51.100.0/24. R-1's default route is R-2
// and R-2's is R-1, so a packet for an address neither knows goes round.
struct TwoRouters {
    design::Document doc;
    DeviceId pc;
    DeviceId r1;
    DeviceId r2;
};

netsim::Ipv4Prefix prefix(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d,
                          std::uint8_t length) {
    return netsim::Ipv4Prefix{netsim::make_ipv4_address(a, b, c, d), length};
}

TwoRouters make_two_routers() {
    TwoRouters net;
    net.pc = design::add_host(net.doc, {0.0f, 0.0f});
    net.r1 = design::add_router(net.doc, {200.0f, 0.0f});
    net.r2 = design::add_router(net.doc, {400.0f, 0.0f});
    REQUIRE(design::set_interface_ipv4(net.doc, net.pc, 0, prefix(192, 0, 2, 1, 24)));
    REQUIRE(
        design::set_default_gateway(net.doc, net.pc, netsim::make_ipv4_address(192, 0, 2, 254)));
    REQUIRE(design::set_interface_ipv4(net.doc, net.r1, 0, prefix(192, 0, 2, 254, 24)));
    REQUIRE(design::set_interface_ipv4(net.doc, net.r1, 1, prefix(10, 0, 0, 1, 30)));
    REQUIRE(design::set_interface_ipv4(net.doc, net.r2, 0, prefix(10, 0, 0, 2, 30)));
    REQUIRE(design::set_interface_ipv4(net.doc, net.r2, 1, prefix(198, 51, 100, 254, 24)));
    REQUIRE(design::add_route(net.doc, net.r1, "0.0.0.0/0", "10.0.0.2"));
    REQUIRE(design::add_route(net.doc, net.r1, "198.51.100.0/24", "10.0.0.2"));
    REQUIRE(design::add_route(net.doc, net.r2, "0.0.0.0/0", "10.0.0.1"));
    REQUIRE(
        design::connect(net.doc, netsim::LinkEndpoint{net.pc, 0}, netsim::LinkEndpoint{net.r1, 0}));
    REQUIRE(
        design::connect(net.doc, netsim::LinkEndpoint{net.r1, 1}, netsim::LinkEndpoint{net.r2, 0}));
    // Something on R-2's second subnet, so that its requests have a cable.
    const DeviceId other = design::add_host(net.doc, {600.0f, 0.0f});
    REQUIRE(design::set_interface_ipv4(net.doc, other, 0, prefix(198, 51, 100, 1, 24)));
    REQUIRE(
        design::connect(net.doc, netsim::LinkEndpoint{net.r2, 1}, netsim::LinkEndpoint{other, 0}));
    return net;
}

RunSession ping_and_finish(const TwoRouters& net, std::string_view destination) {
    RunSession run = start(net.doc);
    REQUIRE(designer::start_ping(run, net.pc, destination));
    netsim::advance_until(run.simulation, 60 * netsim::Second, 1'000'000);
    return run;
}

// The first frame a router forwarded: the one of its first decision.
const Transmission& first_forwarded_by(const RunSession& run, DeviceId router) {
    const std::span<const Transmission> record = netsim::transmissions(run.simulation);
    const auto found = std::ranges::find_if(record, [&](const Transmission& t) {
        return (t.sender == router) && t.decision.has_value();
    });
    REQUIRE(found != record.end());
    return *found;
}

} // namespace

TEST_CASE("a router's decisions say which route and why", "[designer][run][router]") {
    const TwoRouters net = make_two_routers();
    const RunSession run = ping_and_finish(net, "198.51.100.7");
    const Transmission& forwarded = first_forwarded_by(run, net.r1);

    CHECK(designer::frame_kind(run.simulation, forwarded) == designer::FrameKind::Forwarded);
    // Why R-1 sent it, then what R-2 did with it: forwarded, and 3 s later no
    // answer to ARP.
    CHECK(designer::frame_reason(run.simulation, forwarded) ==
          "R-1: 198.51.100.7 matches 198.51.100.0/24 (longest of 2 matches) -> eth1 via "
          "10.0.0.2, TTL 64 -> 63\n"
          "R-2: 198.51.100.7 matches 198.51.100.0/24 (longest of 2 matches) -> eth1, TTL 63 -> "
          "62\n"
          "R-2: 198.51.100.7 did not answer ARP, sent host unreachable to 192.0.2.1");

    const std::optional<netsim::Route> used =
        designer::route_of_frame(run.simulation, net.r1, forwarded);
    REQUIRE(used.has_value());
    CHECK(netsim::to_string(used.value_or(netsim::Route{}).destination) == "198.51.100.0/24");
    CHECK(designer::route_of_frame(run.simulation, net.r2, forwarded).has_value());
    CHECK_FALSE(designer::route_of_frame(run.simulation, net.pc, forwarded).has_value());

    CHECK(designer::ping_terminal(run, net.pc).find("Destination Host Unreachable") !=
          std::string::npos);
}

TEST_CASE("a routing loop ends with time exceeded", "[designer][run][router]") {
    const TwoRouters net = make_two_routers();
    const RunSession run = ping_and_finish(net, "203.0.113.9");
    const std::span<const netsim::RouterDecision> decisions =
        netsim::router_decisions(run.simulation);
    const auto expired = std::ranges::find(decisions, netsim::RouterAction::TtlExpired,
                                           &netsim::RouterDecision::action);
    REQUIRE(expired != decisions.end());
    CHECK(designer::router_decision_text(run.simulation.config, *expired) ==
          "R-2: TTL expired, sent time exceeded to 192.0.2.1");
    CHECK(designer::ping_terminal(run, net.pc).find("Time to live exceeded") != std::string::npos);
}

TEST_CASE("a router's decisions that forward nothing", "[designer][run][router]") {
    const TwoRouters net = make_two_routers();
    netsim::RouterDecision decision;
    decision.device = net.r1;
    decision.source = netsim::make_ipv4_address(192, 0, 2, 1);
    decision.destination = netsim::make_ipv4_address(203, 0, 113, 9);
    const auto text = [&] { return designer::router_decision_text(net.doc.network, decision); };

    decision.action = netsim::RouterAction::NoRoute;
    decision.icmp_error_sent = true;
    CHECK(text() == "R-1: no route to 203.0.113.9, sent network unreachable to 192.0.2.1");
    decision.icmp_error_sent = false;
    CHECK(text() == "R-1: no route to 203.0.113.9: dropped");

    decision.action = netsim::RouterAction::TtlExpired;
    CHECK(text() == "R-1: TTL expired: dropped");

    decision.action = netsim::RouterAction::Delivered;
    decision.destination = netsim::make_ipv4_address(192, 0, 2, 254);
    CHECK(text() == "R-1: 192.0.2.254 is its own address: delivered to R-1");
    decision.destination = netsim::make_ipv4_address(255, 255, 255, 255);
    CHECK(text() == "R-1: 255.255.255.255 is a broadcast address: delivered to R-1, not forwarded");

    decision.action = netsim::RouterAction::DroppedInvalid;
    CHECK(text() == "R-1: the IPv4 header is invalid: dropped");
    decision.action = netsim::RouterAction::DroppedBroadcast;
    CHECK(text() == "R-1: sent to a broadcast or multicast address: not forwarded");
}

TEST_CASE("run to the next frame, when none is coming, leaves the run untouched",
          "[designer][run]") {
    using netsim::designer::NextFrameOutcome;
    const TwoHosts net = make_addressed_hosts();
    RunSession run = start(net.doc);
    REQUIRE(designer::start_ping(run, net.pc1, "192.168.1.20"));
    while (designer::run_to_next_frame(run) == NextFrameOutcome::Reached) {
    }

    // The trial run consumed the timers (ARP entries expiring) and went back.
    // Two runs, one that tried and one that did not, must go on the same way.
    RunSession untried = run;
    REQUIRE(designer::run_to_next_frame(run) == NextFrameOutcome::NoneComing);
    CHECK(netsim::current_time(run.simulation) == netsim::current_time(untried.simulation));
    CHECK(netsim::next_event_time(run.simulation) == netsim::next_event_time(untried.simulation));

    const SimTime later = netsim::current_time(run.simulation) + (120 * netsim::Second);
    netsim::advance_until(run.simulation, later, 1'000'000);
    netsim::advance_until(untried.simulation, later, 1'000'000);
    CHECK(netsim::transmissions(run.simulation).size() ==
          netsim::transmissions(untried.simulation).size());
    CHECK(netsim::router_decisions(run.simulation).size() ==
          netsim::router_decisions(untried.simulation).size());
    CHECK(netsim::switch_decisions(run.simulation).size() ==
          netsim::switch_decisions(untried.simulation).size());
    CHECK(netsim::send_failures(run.simulation).size() ==
          netsim::send_failures(untried.simulation).size());
}
