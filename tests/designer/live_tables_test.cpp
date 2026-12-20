#include <netsim/design/document.hpp>
#include <netsim/host.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "live_tables.hpp"
#include "run_session.hpp"

using Catch::Matchers::WithinAbs;
using netsim::DeviceId;
using netsim::Millisecond;
using netsim::Second;
using netsim::SimTime;
using netsim::SwitchAction;
using netsim::SwitchLearning;
using netsim::designer::RealSecond;
using netsim::designer::RowMark;
using netsim::designer::RowState;
using netsim::designer::RunSession;
namespace design = netsim::design;
namespace designer = netsim::designer;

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

constexpr DeviceId Pc1{1};
constexpr DeviceId Pc2{2};
constexpr DeviceId Sw1{4};

RunSession start(const design::Document& doc) {
    std::vector<netsim::Problem> problems;
    std::optional<RunSession> run = designer::start_run(doc, problems);
    REQUIRE(run.has_value());
    // value_or keeps clang-tidy sure the optional is checked; REQUIRE stops
    // the test before the fallback could be used.
    return std::move(run).value_or(RunSession{});
}

const netsim::DeviceConfig& device(const design::Document& doc, DeviceId id) {
    const netsim::DeviceConfig* found = design::find_device(doc, id);
    REQUIRE(found != nullptr);
    return *found;
}

std::string mac_text(DeviceId id) {
    return netsim::to_string(design::interface_mac(id, 0));
}

} // namespace

// --- Times ----------------------------------------------------------------------

TEST_CASE("time left before an entry expires", "[designer][live_tables]") {
    constexpr SimTime Expiry = 300 * Second;
    CHECK(designer::time_left(Expiry, 0) == std::optional<SimTime>{300 * Second});
    // Just before: one nanosecond left, and the entry still counts.
    CHECK(designer::time_left(Expiry, Expiry - 1) == std::optional<SimTime>{1});
    CHECK(designer::time_left_text(Expiry, Expiry - 1) == "0.000000001");
    // At the expiry time the entry is already absent (switch.hpp), and after.
    CHECK(designer::time_left(Expiry, Expiry) == std::nullopt);
    CHECK(designer::time_left_text(Expiry, Expiry) == "expired");
    CHECK(designer::time_left(Expiry, Expiry + 1) == std::nullopt);
    CHECK(designer::time_left_text(Expiry, Expiry + 1) == "expired");
}

TEST_CASE("ages are read on the simulated clock", "[designer][live_tables]") {
    CHECK(designer::age_text(1 * Second, (13 * Second) + (300 * Millisecond)) == "12.300000000");
    CHECK(designer::age_text(5 * Second, 5 * Second) == "0.000000000");
    // Never negative.
    CHECK(designer::age_text(6 * Second, 5 * Second) == "0.000000000");
}

TEST_CASE("an ARP entry lasts 60 seconds after it was confirmed", "[designer][live_tables]") {
    netsim::ArpEntry entry;
    entry.confirmed_at = 2 * Second;
    CHECK(designer::arp_expiry_time(entry) == 62 * Second);
}

// --- Rows -----------------------------------------------------------------------

TEST_CASE("a row of a switch's MAC table", "[designer][live_tables]") {
    const design::Document doc = three_hosts_on_a_switch();
    netsim::SwitchEntry entry;
    entry.mac = design::interface_mac(Pc2, 0);
    entry.port = 2;
    entry.last_seen = 1 * Second;
    const designer::SwitchEntryRow row =
        designer::switch_entry_row(device(doc, Sw1), entry, (13 * Second) + (300 * Millisecond));
    CHECK(row.mac == "02:00:00:00:02:00");
    CHECK(row.port == "port3");
    CHECK(row.age == "12.300000000");
    CHECK(row.left == "287.700000000");

    const designer::SwitchEntryRow old =
        designer::switch_entry_row(device(doc, Sw1), entry, 301 * Second);
    CHECK(old.left == "expired");
}

TEST_CASE("a row of a host's ARP cache", "[designer][live_tables]") {
    const design::Document doc = three_hosts_on_a_switch();
    netsim::ArpEntry entry;
    entry.interface_index = 0;
    entry.address = netsim::make_ipv4_address(192, 0, 2, 2);
    entry.mac = design::interface_mac(Pc2, 0);
    entry.confirmed_at = 0;
    const designer::ArpEntryRow row =
        designer::arp_entry_row(device(doc, Pc1), entry, (1 * Second) + (500 * Millisecond));
    CHECK(row.address == "192.0.2.2");
    CHECK(row.mac == "02:00:00:00:02:00");
    CHECK(row.interface == "eth0");
    CHECK(row.age == "1.500000000");
    CHECK(row.left == "58.500000000");
}

TEST_CASE("a row for each kind of decision", "[designer][live_tables]") {
    const design::Document doc = three_hosts_on_a_switch();
    netsim::SwitchDecision decision;
    decision.time = 672;
    decision.device = Sw1;
    decision.in_port = 0;
    decision.transmission = 0;
    decision.source = design::interface_mac(Pc1, 0);
    decision.destination = netsim::BroadcastMac;
    decision.action = SwitchAction::Flooded;
    decision.learning = SwitchLearning::Learned;
    decision.out_ports = {1, 2};

    SECTION("flooded") {
        const designer::DecisionRow row = designer::decision_row(doc.network, decision);
        CHECK(row.time == "0.000000672");
        CHECK(row.frame == "1");
        CHECK(row.action == "Flooded");
        CHECK(row.ports == "port1 -> port2, port3");
        CHECK(row.learning == "learned that 02:00:00:00:01:00 is behind port1");
        CHECK(row.explanation == "SW-1 floods every broadcast frame: sent out of port2 and port3");
    }
    SECTION("forwarded") {
        decision.transmission = 5;
        decision.destination = design::interface_mac(Pc2, 0);
        decision.action = SwitchAction::Forwarded;
        decision.learning = SwitchLearning::Refreshed;
        decision.out_ports = {1};
        const designer::DecisionRow row = designer::decision_row(doc.network, decision);
        CHECK(row.frame == "6");
        CHECK(row.action == "Forwarded");
        CHECK(row.ports == "port1 -> port2");
        CHECK(row.learning == "saw 02:00:00:00:01:00 behind port1 again: its age starts over");
        CHECK(row.explanation ==
              "SW-1 knows 02:00:00:00:02:00 is behind port2: forwarded there only");
    }
    SECTION("filtered") {
        decision.destination = design::interface_mac(Pc2, 0);
        decision.action = SwitchAction::Filtered;
        decision.learning = SwitchLearning::Moved;
        decision.out_ports.clear();
        const designer::DecisionRow row = designer::decision_row(doc.network, decision);
        CHECK(row.action == "Filtered");
        CHECK(row.ports == "port1 -> none");
        CHECK(row.learning == "learned that 02:00:00:00:01:00 moved to port1");
    }
    SECTION("dropped") {
        decision.out_ports.clear();
        decision.learning = SwitchLearning::None;
        constexpr std::array<SwitchAction, 3> Drops{
            SwitchAction::DroppedInvalidSource,
            SwitchAction::DroppedReserved,
            SwitchAction::DroppedMalformed,
        };
        for (const SwitchAction action : Drops) {
            decision.action = action;
            const designer::DecisionRow row = designer::decision_row(doc.network, decision);
            CHECK(row.action == "Dropped");
            CHECK(row.ports == "port1 -> none");
            CHECK(row.learning.empty());
            CHECK(row.explanation.starts_with("SW-1 dropped the frame: "));
        }
    }
}

// --- Highlights -----------------------------------------------------------------

TEST_CASE("new and changed rows are highlighted for a moment", "[designer][live_tables]") {
    std::vector<RowMark> marks;
    const std::vector<RowState> first{{"a", "port1"}};
    designer::mark_changes(marks, first, 10 * RealSecond);
    CHECK_THAT(designer::highlight(marks, "a", 10 * RealSecond), WithinAbs(1.0, 1e-6));
    CHECK_THAT(designer::highlight(marks, "a", 11 * RealSecond), WithinAbs(0.5, 1e-6));
    CHECK(designer::highlight(marks, "a", 12 * RealSecond) == 0.0f);
    CHECK(designer::highlight(marks, "b", 10 * RealSecond) == 0.0f);

    // The same content later: still the old change.
    const std::vector<RowState> second{{"a", "port1"}, {"b", "port2"}};
    designer::mark_changes(marks, second, 20 * RealSecond);
    CHECK(designer::highlight(marks, "a", 20 * RealSecond) == 0.0f);
    CHECK_THAT(designer::highlight(marks, "b", 20 * RealSecond), WithinAbs(1.0, 1e-6));

    // A changed content is a change.
    const std::vector<RowState> third{{"a", "port3"}, {"b", "port2"}};
    designer::mark_changes(marks, third, 30 * RealSecond);
    CHECK_THAT(designer::highlight(marks, "a", 30 * RealSecond), WithinAbs(1.0, 1e-6));
    CHECK(designer::highlight(marks, "b", 30 * RealSecond) == 0.0f);

    // A row that is gone is forgotten; if it comes back, it is new again.
    designer::mark_changes(marks, std::span<const RowState>{}, 40 * RealSecond);
    CHECK(marks.empty());
}

// --- A run ----------------------------------------------------------------------

TEST_CASE("three hosts on a switch: the table after the first ping, and after 300 s",
          "[designer][live_tables][switch]") {
    const design::Document doc = three_hosts_on_a_switch();
    RunSession run = start(doc);
    designer::LiveTables tables;
    REQUIRE(designer::start_ping(run, Pc1, "192.0.2.2"));
    // The first request and its reply are over well before 500 ms.
    netsim::advance_until(run.simulation, 500 * Millisecond, 100'000);
    designer::update_live_tables(tables, run.simulation, RealSecond);

    const std::vector<netsim::SwitchEntry> table =
        netsim::switch_table(run.simulation, Sw1).value_or(std::vector<netsim::SwitchEntry>{});
    REQUIRE(table.size() == 2);
    const SimTime now = netsim::current_time(run.simulation);
    const designer::SwitchEntryRow a = designer::switch_entry_row(device(doc, Sw1), table[0], now);
    const designer::SwitchEntryRow b = designer::switch_entry_row(device(doc, Sw1), table[1], now);
    CHECK(a.mac == mac_text(Pc1));
    CHECK(a.port == "port1");
    CHECK(b.mac == mac_text(Pc2));
    CHECK(b.port == "port2");
    // Both rows are new: highlighted.
    REQUIRE(tables.marks.contains(Sw1));
    CHECK(designer::highlight(tables.marks[Sw1], a.mac, tables.real_time) > 0.0f);

    // The switch's decisions, oldest first: the ARP request flooded, then the
    // reply, the echo request and the echo reply forwarded.
    REQUIRE(tables.decisions.contains(Sw1));
    const std::vector<std::size_t>& mine = tables.decisions[Sw1];
    REQUIRE(mine.size() == 4);
    const std::span<const netsim::SwitchDecision> decisions =
        netsim::switch_decisions(run.simulation);
    std::vector<std::string> lines;
    for (const std::size_t index : mine) {
        const designer::DecisionRow row = designer::decision_row(doc.network, decisions[index]);
        lines.push_back(row.frame + ' ' + row.action + ' ' + row.ports);
    }
    const std::vector<std::string> expected{
        "1 Flooded port1 -> port2, port3",
        "4 Forwarded port2 -> port1",
        "6 Forwarded port1 -> port2",
        "8 Forwarded port2 -> port1",
    };
    CHECK(lines == expected);
    CHECK(designer::decision_row(doc.network, decisions[mine[0]]).explanation ==
          "SW-1 floods every broadcast frame: sent out of port2 and port3");
    CHECK(designer::decision_row(doc.network, decisions[mine[1]]).explanation ==
          "SW-1 knows " + mac_text(Pc1) + " is behind port1: forwarded there only");

    // The ping ends after its fourth request (3 s); 300 s after the last frame
    // nothing is left.
    netsim::advance_until(run.simulation, 304 * Second, 1'000'000);
    designer::update_live_tables(tables, run.simulation, RealSecond);
    const std::optional<std::vector<netsim::SwitchEntry>> after =
        netsim::switch_table(run.simulation, Sw1);
    REQUIRE(after.has_value());
    CHECK(after.value_or(std::vector<netsim::SwitchEntry>{}).empty());
    CHECK(tables.marks[Sw1].empty());
    CHECK(tables.real_time == 2 * RealSecond);
}

TEST_CASE("rows of a router's routing table and decisions", "[designer][live_tables]") {
    design::Document doc;
    const DeviceId router = design::add_router(doc, {0.0f, 0.0f});
    const netsim::Ipv4Prefix lan{netsim::make_ipv4_address(192, 0, 2, 254), 24};
    REQUIRE(design::set_interface_ipv4(doc, router, 0, lan));
    REQUIRE(design::add_route(doc, router, "0.0.0.0/0", "192.0.2.1"));
    const netsim::DeviceConfig& config = device(doc, router);
    const std::vector<netsim::Route> table = netsim::routing_table(config);
    REQUIRE(table.size() == 2);

    const designer::RouteRow connected = designer::route_row(config, table[0]);
    CHECK(connected.destination == "192.0.2.0/24");
    CHECK(connected.next_hop == "connected");
    CHECK(connected.interface == "eth0");
    CHECK(connected.kind == "connected");
    const designer::RouteRow fallback = designer::route_row(config, table[1]);
    CHECK(fallback.next_hop == "192.0.2.1");
    CHECK(fallback.kind == "static");

    netsim::RouterDecision decision;
    decision.device = router;
    decision.time = 672;
    decision.transmission = 4;
    decision.action = netsim::RouterAction::TtlExpired;
    decision.out_interface = 1;
    const designer::RouterDecisionRow row = designer::router_decision_row(doc.network, decision);
    CHECK(row.time == "0.000000672");
    CHECK(row.frame == "5");
    CHECK(row.action == "TTL expired");
    CHECK(row.interfaces == "eth0 -> none");
    CHECK(row.explanation == "R-1: TTL expired: dropped");
}
