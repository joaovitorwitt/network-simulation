#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "queues.hpp"
#include "run_session.hpp"

using Catch::Matchers::WithinAbs;
using netsim::DeviceId;
using netsim::Direction;
using netsim::LinkId;
using netsim::Problem;
using netsim::ProblemKind;
using netsim::QueueView;
using netsim::Transmission;
using netsim::TransmissionOutcome;
using netsim::designer::DropMark;
using netsim::designer::DropMarkDuration;
using netsim::designer::RealSecond;
using netsim::designer::RunSession;
namespace design = netsim::design;
namespace designer = netsim::designer;

namespace {

constexpr DeviceId Pc1{1};
constexpr DeviceId Pc2{2};
constexpr LinkId Cable{1};

QueueView queue(std::uint32_t waiting, std::uint32_t capacity) {
    QueueView view;
    view.link = Cable;
    view.waiting = waiting;
    view.capacity = capacity;
    return view;
}

// PC-1 (192.0.2.1/24) and PC-2 (.2) on one cable whose queues hold
// `capacity` frames.
design::Document two_hosts(std::uint32_t capacity) {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {300.0f, 0.0f});
    REQUIRE(design::set_interface_ipv4(
        doc, pc1, 0, netsim::Ipv4Prefix{netsim::make_ipv4_address(192, 0, 2, 1), 24}));
    REQUIRE(design::set_interface_ipv4(
        doc, pc2, 0, netsim::Ipv4Prefix{netsim::make_ipv4_address(192, 0, 2, 2), 24}));
    const netsim::Result<LinkId> link = design::connect(doc, pc1, pc2);
    REQUIRE(link);
    REQUIRE(design::set_queue_capacity(doc, link.value(), capacity));
    return doc;
}

// SW-1, SW-2 and SW-3 cabled in a triangle, with PC-1 (192.0.2.1/24) on
// SW-1: the smallest loop of switches (#69).
design::Document triangle_with_one_host() {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 300.0f});
    REQUIRE(design::set_interface_ipv4(
        doc, pc1, 0, netsim::Ipv4Prefix{netsim::make_ipv4_address(192, 0, 2, 1), 24}));
    const DeviceId sw1 = design::add_switch(doc, {0.0f, 150.0f});
    const DeviceId sw2 = design::add_switch(doc, {-200.0f, 0.0f});
    const DeviceId sw3 = design::add_switch(doc, {200.0f, 0.0f});
    REQUIRE(design::connect(doc, pc1, sw1));
    REQUIRE(design::connect(doc, sw1, sw2));
    REQUIRE(design::connect(doc, sw2, sw3));
    REQUIRE(design::connect(doc, sw3, sw1));
    return doc;
}

RunSession start(const design::Document& doc) {
    std::vector<Problem> problems;
    std::optional<RunSession> run = designer::start_run(doc, problems);
    REQUIRE(run.has_value());
    // value_or keeps clang-tidy sure the optional is checked; REQUIRE stops
    // the test before the fallback could be used.
    return std::move(run).value_or(RunSession{});
}

Problem loop_warning(std::string message) {
    Problem problem;
    problem.kind = ProblemKind::SwitchLoop;
    problem.severity = netsim::Severity::Warning;
    problem.link = Cable;
    problem.message = std::move(message);
    return problem;
}

} // namespace

// --- Queue bars -----------------------------------------------------------------

TEST_CASE("a queue's bar is as full as the queue", "[designer][queues]") {
    CHECK_THAT(designer::queue_fill(queue(0, 8)), WithinAbs(0.0, 1e-6));
    CHECK_THAT(designer::queue_fill(queue(3, 8)), WithinAbs(0.375, 1e-6));
    CHECK_THAT(designer::queue_fill(queue(8, 8)), WithinAbs(1.0, 1e-6));
    CHECK_THAT(designer::queue_fill(queue(1, 1)), WithinAbs(1.0, 1e-6));
    // A queue of capacity 0 never holds a frame.
    CHECK_THAT(designer::queue_fill(queue(0, 0)), WithinAbs(0.0, 1e-6));

    CHECK(!designer::queue_full(queue(7, 8)));
    CHECK(designer::queue_full(queue(8, 8)));
    CHECK(designer::queue_full(queue(0, 0)));

    CHECK(designer::queue_fill_text(queue(3, 8)) == "3/8");
    CHECK(designer::queue_fill_text(queue(100, 100)) == "100/100");
}

TEST_CASE("only queues that hold frames get a bar", "[designer][queues]") {
    QueueView sending = queue(0, 8);
    sending.sending = true;
    QueueView waiting = queue(2, 8);
    waiting.direction = Direction::BToA;
    const std::vector<QueueView> views{queue(0, 8), sending, waiting};

    const std::vector<QueueView> drawn = designer::queues_to_draw(views);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn.front() == waiting);
    CHECK(designer::queues_to_draw(std::span<const QueueView>{}).empty());
}

TEST_CASE("a queue in words", "[designer][queues]") {
    CHECK(designer::queue_summary(queue(0, 8)) == "empty, 0 dropped");
    QueueView sending = queue(0, 8);
    sending.sending = true;
    CHECK(designer::queue_summary(sending) == "empty, sending, 0 dropped");
    QueueView full = queue(100, 100);
    full.sending = true;
    full.dropped = 1234;
    CHECK(designer::queue_summary(full) == "100 of 100 waiting, 1,234 dropped");
}

// --- Dropped frames -------------------------------------------------------------

TEST_CASE("a queue that drops a frame gets a mark that fades", "[designer][queues]") {
    QueueView a_to_b = queue(0, 8);
    QueueView b_to_a = queue(0, 8);
    b_to_a.direction = Direction::BToA;
    std::vector<DropMark> marks;

    // The first look: no drop yet, nothing to draw.
    designer::update_drop_marks(marks, std::vector<QueueView>{a_to_b, b_to_a}, 0);
    REQUIRE(marks.size() == 2);
    CHECK(marks[1].direction == Direction::BToA);
    CHECK_THAT(designer::drop_mark_strength(marks[0]), WithinAbs(0.0, 1e-6));

    // A drop: its mark is at full strength, the other queue's is not.
    a_to_b.dropped = 1;
    designer::update_drop_marks(marks, std::vector<QueueView>{a_to_b, b_to_a}, RealSecond / 60);
    CHECK(marks[0].dropped == 1);
    CHECK_THAT(designer::drop_mark_strength(marks[0]), WithinAbs(1.0, 1e-6));
    CHECK_THAT(designer::drop_mark_strength(marks[1]), WithinAbs(0.0, 1e-6));

    // Paused: no time passes for the marks.
    designer::update_drop_marks(marks, std::vector<QueueView>{a_to_b, b_to_a}, 0);
    CHECK_THAT(designer::drop_mark_strength(marks[0]), WithinAbs(1.0, 1e-6));

    // Halfway, then gone; a long frame cannot make the age wrap around.
    designer::update_drop_marks(marks, std::vector<QueueView>{a_to_b, b_to_a},
                                DropMarkDuration / 2);
    CHECK_THAT(designer::drop_mark_strength(marks[0]), WithinAbs(0.5, 1e-6));
    designer::update_drop_marks(marks, std::vector<QueueView>{a_to_b, b_to_a}, 100 * RealSecond);
    CHECK(marks[0].age == DropMarkDuration);
    CHECK_THAT(designer::drop_mark_strength(marks[0]), WithinAbs(0.0, 1e-6));

    // Another drop brings it back.
    a_to_b.dropped = 3;
    designer::update_drop_marks(marks, std::vector<QueueView>{a_to_b, b_to_a}, RealSecond / 60);
    CHECK(marks[0].dropped == 3);
    CHECK_THAT(designer::drop_mark_strength(marks[0]), WithinAbs(1.0, 1e-6));

    // Other queues (a new run): the marks are rebuilt.
    designer::update_drop_marks(marks, std::vector<QueueView>{b_to_a}, 0);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].direction == Direction::BToA);
    CHECK(marks[0].dropped == 0);
}

TEST_CASE("a full queue drops a frame and says why", "[designer][queues]") {
    // Three test frames at once on a cable whose queue holds one: the first
    // goes on the wire, the second waits, the third is dropped.
    RunSession run = start(two_hosts(1));
    for (int i = 0; i < 3; ++i) {
        REQUIRE(designer::send_test_frame(run, Pc1, Pc2));
    }
    REQUIRE(netsim::advance_until(run.simulation, 0, 1000) == netsim::AdvanceResult::ReachedTime);

    const std::optional<QueueView> view =
        netsim::queue_view(run.simulation, Cable, Direction::AToB);
    REQUIRE(view.has_value());
    const QueueView sent = view.value_or(QueueView{});
    CHECK(sent.sending);
    CHECK(sent.waiting == 1);
    CHECK(sent.dropped == 1);
    CHECK(designer::queue_fill_text(sent) == "1/1");
    CHECK(designer::queue_full(sent));
    CHECK(designer::queue_summary(sent) == "1 of 1 waiting, 1 dropped");
    CHECK(designer::queue_direction_text(run.simulation.config, sent) == "PC-1 eth0 -> PC-2 eth0");

    const std::span<const Transmission> record = netsim::transmissions(run.simulation);
    REQUIRE(record.size() == 2);
    CHECK(designer::drop_reason(run.simulation, record[0]).empty());
    REQUIRE(record[1].outcome == TransmissionOutcome::DroppedQueueFull);
    CHECK(designer::drop_reason(run.simulation, record[1]) ==
          "dropped by PC-1 eth0: queue full, 1 frame waiting");

    // With room for two, four frames at once: the reason counts in the plural.
    RunSession larger = start(two_hosts(2));
    for (int i = 0; i < 4; ++i) {
        REQUIRE(designer::send_test_frame(larger, Pc1, Pc2));
    }
    REQUIRE(netsim::advance_until(larger.simulation, 0, 1000) ==
            netsim::AdvanceResult::ReachedTime);
    const std::span<const Transmission> larger_record = netsim::transmissions(larger.simulation);
    REQUIRE(larger_record.size() == 2);
    CHECK(designer::drop_reason(larger.simulation, larger_record[1]) ==
          "dropped by PC-1 eth0: queue full, 2 frames waiting");
}

TEST_CASE("a frame sent without a cable is dropped at once", "[designer][queues]") {
    design::Document doc = two_hosts(1);
    const DeviceId pc3 = design::add_host(doc, {0.0f, 300.0f});
    RunSession run = start(doc);
    REQUIRE(designer::send_test_frame(run, pc3, Pc1));
    REQUIRE(netsim::advance_until(run.simulation, 0, 1000) == netsim::AdvanceResult::ReachedTime);

    const std::span<const Transmission> record = netsim::transmissions(run.simulation);
    REQUIRE(record.size() == 1);
    CHECK(designer::drop_reason(run.simulation, record[0]) == "dropped by PC-3 eth0: no cable");
}

// --- Pauses ---------------------------------------------------------------------

TEST_CASE("the pause message without a loop", "[designer][queues]") {
    CHECK(designer::budget_pause_message({}) ==
          "Paused: too many events at once (more than 10,000 in one frame). Lower the speed, "
          "then press Play.");
    CHECK(designer::record_pause_message(1'000'000, {}) ==
          "Paused: 1,000,000 frames recorded. Is there a broadcast storm? Press Play to record "
          "1,000,000 more.");

    // Other problems do not count.
    Problem other = loop_warning("not a loop");
    other.kind = ProblemKind::GatewayOutsideSubnet;
    const std::vector<Problem> problems{other};
    CHECK(designer::budget_pause_message(problems) == designer::budget_pause_message({}));
}

TEST_CASE("the pause message names the loop", "[designer][queues]") {
    const std::string loop = "\"SW-1\", \"SW-2\" and \"SW-3\" form a loop: without STP, a "
                             "broadcast frame will circle forever "
                             "(broadcast storm)";
    std::vector<Problem> problems{loop_warning(loop)};
    CHECK(designer::budget_pause_message(problems) ==
          "Paused: too many events at once. " + loop + ". Remove one of its cables.");
    CHECK(designer::record_pause_message(1'000'500, problems) ==
          "Paused: 1,000,500 frames recorded. " + loop +
              ". Remove one of its cables. Press Play to record 1,000,000 more.");

    // More loops: the first is named, the others counted.
    problems.push_back(loop_warning("SW-4, SW-5 and SW-6 form a loop"));
    CHECK(designer::budget_pause_message(problems) ==
          "Paused: too many events at once. " + loop +
              ". Remove one of its cables. See Problems for 1 more loop.");
    problems.push_back(loop_warning("SW-7, SW-8 and SW-9 form a loop"));
    CHECK(designer::budget_pause_message(problems).ends_with("See Problems for 2 more loops."));
}

TEST_CASE("one ping in a triangle of switches makes a storm that pauses the run",
          "[designer][queues]") {
    const design::Document doc = triangle_with_one_host();
    const std::vector<Problem> problems = netsim::validate(doc.network);
    REQUIRE(!netsim::has_errors(problems));

    // An address nobody has: PC-1 broadcasts an ARP request, and the switches
    // pass it around the triangle forever.
    RunSession run = start(doc);
    REQUIRE(designer::start_ping(run, Pc1, "192.0.2.99"));
    run.speed = designer::MaxSpeed;
    CHECK(designer::update_run(run, designer::MaxRealStep) ==
          designer::UpdateOutcome::BudgetExceeded);
    CHECK(run.paused);

    // The message names the loop that validate() found.
    const std::string message = designer::budget_pause_message(problems);
    CHECK(message.starts_with(
        "Paused: too many events at once. \"SW-1\", \"SW-2\" and \"SW-3\" form a loop"));
    CHECK(message.ends_with("Remove one of its cables."));
}

TEST_CASE("a run pauses when its record reaches the limit", "[designer][queues]") {
    // Capacity 1: of three frames at once, one is sent and one dropped, so the
    // record holds two.
    RunSession run = start(two_hosts(1));
    run.record_limit = 2;
    for (int i = 0; i < 3; ++i) {
        REQUIRE(designer::send_test_frame(run, Pc1, Pc2));
    }
    CHECK(designer::update_run(run, RealSecond / 60) == designer::UpdateOutcome::RecordLimit);
    CHECK(run.paused);
    // Play goes on for another RecordLimitStep frames.
    CHECK(run.record_limit == 2 + designer::RecordLimitStep);
    run.paused = false;
    CHECK(designer::update_run(run, RealSecond / 60) == designer::UpdateOutcome::Advanced);
}

TEST_CASE("counts with a comma every three digits", "[designer][queues]") {
    CHECK(designer::group_digits(0) == "0");
    CHECK(designer::group_digits(999) == "999");
    CHECK(designer::group_digits(1000) == "1,000");
    CHECK(designer::group_digits(65535) == "65,535");
    CHECK(designer::group_digits(1'000'000) == "1,000,000");
    CHECK(designer::group_digits(123'456'789) == "123,456,789");
}
