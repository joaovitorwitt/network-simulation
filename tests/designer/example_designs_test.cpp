// File > Examples: every design in examples/ is listed in the menu, loads without errors
// and does what its title says (ping replies, no reply, time exceeded, a flood).

#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "document_file.hpp"
#include "example_designs.hpp"

namespace designer = netsim::designer;
namespace design = netsim::design;

namespace {

std::string example_path(std::string_view file) {
    return std::string{NETSIM_EXAMPLES_DIR} + "/" + std::string{file};
}

design::Document load_example(std::string_view file) {
    const netsim::Result<design::Document> loaded = designer::load_design(example_path(file));
    INFO(file);
    INFO((loaded ? std::string{} : loaded.error().message));
    REQUIRE(loaded);
    return loaded.value();
}

netsim::DeviceId device_named(const design::Document& doc, std::string_view name) {
    for (const netsim::DeviceConfig& device : doc.network.devices) {
        if (device.name == name) {
            return device.id;
        }
    }
    FAIL("no device named " << name);
    return netsim::DeviceId{};
}

netsim::Ipv4Address address(std::string_view text) {
    const netsim::Result<netsim::Ipv4Address> parsed = netsim::parse_ipv4_address(text);
    REQUIRE(parsed);
    return parsed.value();
}

struct PingResult {
    netsim::AdvanceResult advance = netsim::AdvanceResult::ReachedTime;
    netsim::PingRun run;
    std::size_t transmissions = 0;
};

// One ping from the named device, for up to 60 simulated seconds or `budget` events.
PingResult ping(const design::Document& doc, std::string_view from, std::string_view to,
                std::uint32_t count, std::uint64_t budget = 100'000) {
    netsim::Result<netsim::Simulation> created = netsim::create_simulation(doc.network);
    REQUIRE(created);
    netsim::Simulation sim = std::move(created.value());
    netsim::StartPing start;
    start.device = device_named(doc, from);
    start.destination = address(to);
    start.count = count;
    REQUIRE(netsim::schedule_command(sim, 0, start));
    PingResult result;
    result.advance = netsim::advance_until(sim, 60 * netsim::Second, budget);
    const std::optional<std::span<const netsim::PingRun>> runs =
        netsim::ping_runs(sim, start.device);
    if (runs && runs->size() == 1) {
        result.run = runs->front();
    }
    result.transmissions = netsim::transmissions(sim).size();
    return result;
}

std::size_t outcomes(const netsim::PingRun& run, netsim::PingOutcome outcome) {
    return static_cast<std::size_t>(
        std::count_if(run.probes.begin(), run.probes.end(),
                      [outcome](const netsim::PingProbe& p) { return p.outcome == outcome; }));
}

std::string read_file(const std::string& path) {
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

} // namespace

TEST_CASE("every example loads, is written the way the program writes it, and is valid",
          "[designer][examples]") {
    for (const designer::ExampleDesign& example : designer::ExampleDesigns) {
        INFO(example.file);
        const design::Document doc = load_example(example.file);
        CHECK(!doc.network.devices.empty());
        CHECK(!netsim::has_errors(netsim::validate(doc.network)));
        // Saving what was opened gives the file again.
        const netsim::Result<std::string> saved = design::document_to_json(doc);
        REQUIRE(saved);
        CHECK(saved.value() == read_file(example_path(example.file)));
    }
}

TEST_CASE("the menu lists every file in examples/ and nothing else", "[designer][examples]") {
    std::set<std::string> on_disk;
    for (const std::filesystem::directory_entry& entry :
         std::filesystem::directory_iterator{NETSIM_EXAMPLES_DIR}) {
        on_disk.insert(entry.path().filename().string());
    }
    std::set<std::string> listed;
    for (const designer::ExampleDesign& example : designer::ExampleDesigns) {
        CHECK(!example.title.empty());
        CHECK(!example.hint.empty());
        CHECK(listed.insert(std::string{example.file}).second);
    }
    CHECK(listed == on_disk);
    CHECK(listed.size() == 7);
}

TEST_CASE("example: two hosts ping each other", "[designer][examples]") {
    const PingResult result = ping(load_example("two-hosts.json"), "PC-1", "192.168.1.20", 4);
    CHECK(outcomes(result.run, netsim::PingOutcome::Reply) == 4);
}

TEST_CASE("example: three hosts on a switch ping through it", "[designer][examples]") {
    const design::Document doc = load_example("three-hosts-switch.json");
    CHECK(doc.network.devices.size() == 4);
    const PingResult result = ping(doc, "PC-A", "192.0.2.2", 4);
    CHECK(outcomes(result.run, netsim::PingOutcome::Reply) == 4);
}

TEST_CASE("example: two subnets ping across the router", "[designer][examples]") {
    const PingResult result = ping(load_example("two-subnets.json"), "PC-A", "198.51.100.10", 4);
    CHECK(outcomes(result.run, netsim::PingOutcome::Reply) == 4);
}

TEST_CASE("example: the forgotten gateway gets no reply, and one line fixes it",
          "[designer][examples]") {
    design::Document doc = load_example("forgotten-gateway.json");
    const PingResult broken = ping(doc, "PC-A", "198.51.100.10", 4);
    CHECK(outcomes(broken.run, netsim::PingOutcome::NoReply) == 4);

    REQUIRE(design::set_default_gateway(doc, device_named(doc, "PC-B"), address("198.51.100.1")));
    const PingResult fixed = ping(doc, "PC-A", "198.51.100.10", 4);
    CHECK(outcomes(fixed.run, netsim::PingOutcome::Reply) == 4);
    // The fixed design is the "two subnets" example.
    CHECK(doc.network == load_example("two-subnets.json").network);
}

TEST_CASE("example: the routing loop ends with time exceeded", "[designer][examples]") {
    const PingResult result = ping(load_example("routing-loop.json"), "PC-A", "203.0.113.9", 1);
    CHECK(outcomes(result.run, netsim::PingOutcome::TimeExceeded) == 1);
}

TEST_CASE("example: the switching loop floods the network", "[designer][examples]") {
    const design::Document doc = load_example("switching-loop.json");
    // The same ping on one switch ends with a handful of frames; in the ring the broadcast
    // never stops, so the run does not finish within its event budget.
    const PingResult result = ping(doc, "PC-A", "192.0.2.20", 1, 5'000);
    CHECK(result.advance == netsim::AdvanceResult::BudgetExceeded);
    CHECK(result.transmissions > 1'000);
}

TEST_CASE("example: the campus of 50 devices pings across the router", "[designer][examples]") {
    const design::Document doc = load_example("campus.json");
    CHECK(doc.network.devices.size() == 50);
    const PingResult result = ping(doc, "PC-1", "10.0.3.20", 4);
    CHECK(outcomes(result.run, netsim::PingOutcome::Reply) == 4);
}
