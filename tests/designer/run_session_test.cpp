#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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

TEST_CASE("times and speeds are formatted for people", "[designer][run]") {
    CHECK(designer::format_seconds(0) == "0.000000000");
    CHECK(designer::format_seconds(1234) == "0.000001234");
    CHECK(designer::format_seconds((3 * netsim::Second) + 5) == "3.000000005");

    CHECK(designer::format_speed(100) == "100 ns/s");
    CHECK(designer::format_speed(Microsecond) == "1 us/s");
    CHECK(designer::format_speed(500 * Microsecond) == "500 us/s");
    CHECK(designer::format_speed(2 * netsim::Millisecond) == "2 ms/s");
    CHECK(designer::format_speed(designer::MaxSpeed) == "real time");
}
