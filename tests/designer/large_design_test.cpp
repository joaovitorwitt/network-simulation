// A design of 50 devices (issue #114): the work a run does for every drawn frame, and the
// work the editor does while a design is edited. The guards count things (events, frames,
// validations, steps) and keep their time limits so loose that only a real blow-up trips
// them: CI machines, and the sanitizers, differ a lot in speed.
//
// Measured on a release build (WSL2, one core), for the numbers in the pull request:
//   campus, 20 pings across the router:     0.0015 ms per frame, worst 0.4 ms
//   ring of 10 switches, a broadcast storm:  2.6 ms per frame (10 000 events), worst 76 ms
//                                            (the record's vector growing at 1M frames)
//   validate 0.18 ms, JSON 0.2 ms, start of a run 0.25 ms, record_edits 0.001 ms,
//   hit_test 0.002 ms, 1M frames of record: 200 MB.

#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "document_file.hpp"
#include "edit_history.hpp"
#include "properties.hpp"
#include "queues.hpp"
#include "run_session.hpp"

namespace design = netsim::design;
namespace designer = netsim::designer;

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

std::uint8_t octet(std::uint32_t value) {
    return static_cast<std::uint8_t>(value);
}

constexpr std::array<std::uint32_t, 3> HostsPerSubnet{16, 15, 15};

// One router, three switches and 46 hosts: 50 devices on three subnets, 10.0.N.0/24, the
// router at .1 on each. The file examples/campus.json is this design.
design::Document campus() {
    design::Document doc;
    const netsim::DeviceId router = design::add_router(doc, {0.0f, 0.0f});
    REQUIRE(design::rename_device(doc, router, "R-1"));
    REQUIRE(design::set_interface_count(doc, router, 3));
    std::uint32_t host_number = 1;
    for (std::uint32_t subnet = 0; subnet < HostsPerSubnet.size(); ++subnet) {
        const std::uint32_t hosts = HostsPerSubnet[subnet];
        const float middle = (static_cast<float>(subnet) - 1.0f) * 1400.0f;
        const netsim::DeviceId sw = design::add_switch(doc, {middle, 200.0f});
        REQUIRE(design::rename_device(doc, sw, "SW-" + std::to_string(subnet + 1)));
        REQUIRE(design::set_interface_count(doc, sw, hosts + 1));
        const netsim::Ipv4Address gateway = netsim::make_ipv4_address(10, 0, octet(subnet + 1), 1);
        REQUIRE(design::set_interface_ipv4(doc, router, subnet, netsim::Ipv4Prefix{gateway, 24}));
        REQUIRE(design::connect(doc, router, sw));
        for (std::uint32_t i = 0; i < hosts; ++i) {
            const float x =
                middle + ((static_cast<float>(i) - (static_cast<float>(hosts) / 2.0f)) * 85.0f);
            const float y = 380.0f + ((i % 2 == 0) ? 0.0f : 90.0f);
            const netsim::DeviceId host = design::add_host(doc, {x, y});
            REQUIRE(design::rename_device(doc, host, "PC-" + std::to_string(host_number)));
            const netsim::Ipv4Address address =
                netsim::make_ipv4_address(10, 0, octet(subnet + 1), octet(i + 10));
            REQUIRE(design::set_interface_ipv4(doc, host, 0, netsim::Ipv4Prefix{address, 24}));
            REQUIRE(design::set_default_gateway(doc, host, gateway));
            REQUIRE(design::connect(doc, host, sw));
            ++host_number;
        }
    }
    return doc;
}

// Ten switches in a ring, with no spanning tree, and four hosts on each: 50 devices.
// One broadcast never stops.
design::Document switch_ring() {
    design::Document doc;
    std::vector<netsim::DeviceId> switches;
    for (std::uint32_t s = 0; s < 10; ++s) {
        const netsim::DeviceId sw = design::add_switch(doc, {static_cast<float>(s) * 200.0f, 0.0f});
        REQUIRE(design::set_interface_count(doc, sw, 6));
        switches.push_back(sw);
    }
    for (std::uint32_t s = 0; s < 10; ++s) {
        REQUIRE(design::connect(doc, switches[s], switches[(s + 1) % 10]));
        for (std::uint32_t h = 0; h < 4; ++h) {
            const float y = 100.0f + (static_cast<float>(h) * 60.0f);
            const netsim::DeviceId host =
                design::add_host(doc, {static_cast<float>(s) * 200.0f, y});
            const netsim::Ipv4Address address =
                netsim::make_ipv4_address(10, 0, 0, octet(10 + (s * 4) + h));
            REQUIRE(design::set_interface_ipv4(doc, host, 0, netsim::Ipv4Prefix{address, 24}));
            REQUIRE(design::connect(doc, host, switches[s]));
        }
    }
    return doc;
}

designer::RunSession start(const design::Document& doc) {
    std::vector<netsim::Problem> problems;
    std::optional<designer::RunSession> run = designer::start_run(doc, problems);
    REQUIRE(run.has_value());
    return std::move(run).value_or(designer::RunSession{});
}

// What the editor asks of the run on every drawn frame, apart from ImGui itself.
std::size_t frame_work(const designer::RunSession& run) {
    const std::vector<designer::FrameInFlight> frames = designer::frames_in_flight(run);
    for (const designer::FrameInFlight& frame : frames) {
        (void)designer::frame_kind(run.simulation,
                                   netsim::transmissions(run.simulation)[frame.transmission]);
    }
    const std::vector<netsim::QueueView> views = netsim::queue_views(run.simulation);
    (void)designer::queues_to_draw(views);
    return frames.size();
}

} // namespace

TEST_CASE("the campus has 50 devices, no problems, and is the file in examples/",
          "[designer][perf]") {
    const design::Document doc = campus();
    CHECK(doc.network.devices.size() == 50);
    CHECK(doc.network.links.size() == 49);
    CHECK(netsim::validate(doc.network).empty());

    const netsim::Result<design::Document> loaded =
        designer::load_design(std::string{NETSIM_EXAMPLES_DIR} + "/campus.json");
    REQUIRE(loaded);
    CHECK(loaded.value() == doc);
}

TEST_CASE("20 pings across the campus finish quickly, in few events and frames",
          "[designer][perf]") {
    const design::Document doc = campus();
    designer::RunSession run = start(doc);
    int pings = 0;
    for (const netsim::DeviceConfig& device : doc.network.devices) {
        // The first 20 hosts, in subnets 1 and 2, ping a host of subnet 3.
        if (device.kind == netsim::DeviceKind::Host && pings < 20) {
            REQUIRE(designer::start_ping(run, device.id, "10.0.3.20"));
            ++pings;
        }
    }

    const auto start_time = Clock::now();
    std::size_t most_in_flight = 0;
    std::uint64_t over_budget = 0;
    // 600 drawn frames of 16 ms at real speed: 9.6 s of simulated time, the pings take 3 s.
    run.speed = designer::MaxSpeed;
    for (int frame = 0; frame < 600; ++frame) {
        const designer::UpdateOutcome outcome = designer::update_run(run, 16'000'000);
        over_budget += (outcome == designer::UpdateOutcome::BudgetExceeded) ? 1 : 0;
        most_in_flight = std::max(most_in_flight, frame_work(run));
    }
    CHECK(seconds_since(start_time) < 20.0);
    CHECK(over_budget == 0);
    CHECK(netsim::current_time(run.simulation) > 5 * netsim::Second);

    // Every ping is answered, and the record stays small: ARP, a few ICMP frames each.
    for (const netsim::DeviceConfig& device : doc.network.devices) {
        const auto runs = netsim::ping_runs(run.simulation, device.id);
        if (!runs.has_value() || runs->empty()) {
            continue;
        }
        const netsim::PingRun& ping_run = runs->front();
        CHECK(std::ranges::all_of(ping_run.probes, [](const netsim::PingProbe& probe) {
            return probe.outcome == netsim::PingOutcome::Reply;
        }));
    }
    const std::size_t record = netsim::transmissions(run.simulation).size();
    CHECK(record > 100);
    CHECK(record < 5'000);
    // The drawn frame only looks at what is still on a cable.
    CHECK(run.first_unfinished + 100 > record);
    CHECK(most_in_flight < 200);

    // Skipping to the next frame copies the run once: quick when the record is short.
    const auto next_start = Clock::now();
    (void)designer::run_to_next_frame(run);
    CHECK(seconds_since(next_start) < 5.0);
}

TEST_CASE("a broadcast storm in 50 devices keeps each frame's work bounded", "[designer][perf]") {
    const design::Document doc = switch_ring();
    CHECK(doc.network.devices.size() == 50);
    designer::RunSession run = start(doc);
    run.speed = designer::MaxSpeed;
    REQUIRE(designer::start_ping(run, netsim::DeviceId{11}, "10.0.0.60"));

    const auto start_time = Clock::now();
    std::size_t last_record = 0;
    constexpr int Frames = 20;
    for (int frame = 0; frame < Frames; ++frame) {
        run.paused = false;
        // Real time is cut to MaxRealStep, so the storm asks for more events than the budget
        // allows and the run is paused at the budget, every frame.
        const designer::UpdateOutcome outcome = designer::update_run(run, 16'000'000);
        CHECK(outcome == designer::UpdateOutcome::BudgetExceeded);
        const std::size_t record = netsim::transmissions(run.simulation).size();
        // One event sends at most a handful of frames (a flood), so the record grows by a
        // bounded amount per frame.
        CHECK(record - last_record <= 10 * designer::EventBudgetPerFrame);
        last_record = record;
        (void)frame_work(run);
    }
    CHECK(seconds_since(start_time) < 60.0);
    // The frames on the cables are found from first_unfinished on: far fewer than the record.
    CHECK(designer::frames_in_flight(run).size() < 100);
    CHECK(run.first_unfinished + 1'000 > last_record);
}

TEST_CASE("editing 50 devices does no repeated work", "[designer][perf]") {
    design::Document doc = campus();

    // The problems are computed once, then again only when the network changes.
    designer::ProblemList list;
    for (int frame = 0; frame < 100; ++frame) {
        (void)designer::refresh_problems(list, doc.network);
    }
    CHECK(list.validations == 1);

    // A frame with no edit records no step; a drag, once, at its end.
    designer::EditHistory history;
    designer::reset_history(history, doc);
    for (int frame = 0; frame < 100; ++frame) {
        CHECK_FALSE(designer::record_edits(history, doc, std::nullopt));
    }
    const netsim::DeviceId dragged{2};
    for (int frame = 0; frame < 30; ++frame) {
        REQUIRE(design::move_device(doc, dragged, {static_cast<float>(frame), 5.0f}));
        CHECK_FALSE(designer::record_edits(history, doc, dragged));
    }
    CHECK(designer::record_edits(history, doc, std::nullopt));
    CHECK(history.steps.past.size() == 1);

    // Saving, opening and starting a run take a small part of a frame, 20 times over.
    const auto start_time = Clock::now();
    for (int i = 0; i < 20; ++i) {
        const netsim::Result<std::string> text = design::document_to_json(doc);
        REQUIRE(text);
        REQUIRE(design::document_from_json(text.value(), "campus"));
        REQUIRE(netsim::create_simulation(doc.network));
        (void)netsim::validate(doc.network);
    }
    CHECK(seconds_since(start_time) < 20.0);
}
