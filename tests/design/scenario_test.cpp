// The version 1 scenario of docs/roadmap.md, "The scenario it must support",
// from the design document to the captured bytes, without the editor. Then a
// routing loop. No files, so it runs on every platform, WebAssembly included.

#include <netsim/checksum.hpp>
#include <netsim/design/document.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/packet_trace.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/ping_text.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "scenario_designs.hpp"

using netsim::DeviceId;
using netsim::Ipv4Address;
using netsim::PingOutcome;
using netsim::PingRun;
using netsim::Simulation;
using netsim::Transmission;

namespace {

// A run of the design with one ping from `from`, until nothing is left to do
// or 60 simulated seconds pass.
Simulation run_ping(const netsim::design::Document& doc, DeviceId from, Ipv4Address to,
                    std::uint32_t count) {
    netsim::Result<Simulation> created = netsim::create_simulation(doc.network);
    REQUIRE(created);
    Simulation sim = std::move(created.value());
    netsim::StartPing ping;
    ping.device = from;
    ping.destination = to;
    ping.count = count;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    REQUIRE(netsim::advance_until(sim, 60 * netsim::Second, 100'000) ==
            netsim::AdvanceResult::ReachedTime);
    return sim;
}

PingRun only_ping(const Simulation& sim, DeviceId device) {
    const std::optional<std::span<const PingRun>> runs = netsim::ping_runs(sim, device);
    if (!runs || runs->size() != 1) {
        return {};
    }
    return runs->front();
}

std::size_t replies(const PingRun& run) {
    std::size_t count = 0;
    for (const netsim::PingProbe& probe : run.probes) {
        if (probe.outcome == PingOutcome::Reply) {
            ++count;
        }
    }
    return count;
}

// How many frames in the capture of one host's interface are IPv4 packets from
// `source`. ARP frames are not counted.
std::size_t ipv4_from(const Simulation& sim, const netsim::design::Document& doc, DeviceId device,
                      Ipv4Address source) {
    std::size_t count = 0;
    for (const netsim::PcapRecord& record :
         netsim::capture_interface(netsim::transmissions(sim), doc.network, device, 0)) {
        const std::optional<netsim::ReceivedIpv4Header> ip = netsim::frame_ipv4_header(record.data);
        if (ip && ip->header.source == source) {
            ++count;
        }
    }
    return count;
}

// The IPv4 header's bytes in an Ethernet frame (no options).
std::span<const std::uint8_t> ip_header_bytes(const Transmission& t) {
    return std::span{t.frame}.subspan(netsim::EthernetHeaderSize, netsim::Ipv4HeaderSize);
}

} // namespace

TEST_CASE("version 1: the forgotten gateway is found, fixed and inspected", "[design][scenario]") {
    netsim::design::Document doc = netsim::test::forgotten_gateway();

    // 1. Nothing in the design is an error: the student can run it.
    CHECK(!netsim::has_errors(netsim::validate(doc.network)));

    // 2. The ping fails: the request reaches PC-B, and no reply leaves it.
    {
        const Simulation sim = run_ping(doc, netsim::test::PcA, netsim::test::PcBAddress, 4);
        const PingRun run = only_ping(sim, netsim::test::PcA);
        REQUIRE(run.probes.size() == 4);
        for (const netsim::PingProbe& probe : run.probes) {
            CHECK(probe.outcome == PingOutcome::NoReply);
        }
        CHECK(ipv4_from(sim, doc, netsim::test::PcB, netsim::test::PcAAddress) == 4);
        CHECK(ipv4_from(sim, doc, netsim::test::PcB, netsim::test::PcBAddress) == 0);

        // PC-B had a reply to send for each request, and no route for it.
        std::size_t unreachable = 0;
        for (const netsim::SendFailure& failure : netsim::send_failures(sim)) {
            CHECK(failure.device == netsim::test::PcB);
            CHECK(failure.destination == netsim::test::PcAAddress);
            CHECK(failure.protocol == netsim::Ipv4ProtocolIcmp);
            CHECK(failure.reason == netsim::SendFailureReason::NetworkUnreachable);
            ++unreachable;
        }
        CHECK(unreachable == 4);
    }

    // 3. With the gateway set, the ping works.
    REQUIRE(netsim::design::set_default_gateway(doc, netsim::test::PcB, netsim::test::Router1Eth1));
    const Simulation sim = run_ping(doc, netsim::test::PcA, netsim::test::PcBAddress, 4);
    CHECK(replies(only_ping(sim, netsim::test::PcA)) == 4);
    CHECK(netsim::send_failures(sim).empty());

    // 4. The first echo request, before and after the router. It crosses four
    // cables: PC-A - SW-1 - R-1 - SW-2 - PC-B.
    const std::span<const Transmission> record = netsim::transmissions(sim);
    std::optional<std::size_t> first;
    for (std::size_t i = 0; i < record.size() && !first; ++i) {
        if (netsim::frame_ipv4_header(record[i].frame)) {
            first = i;
        }
    }
    const std::optional<netsim::PacketId> id = netsim::packet_id(record[first.value_or(0)].frame);
    REQUIRE(id.has_value());
    const std::vector<std::size_t> hops =
        netsim::find_packet(record, id.value_or(netsim::PacketId{}));
    REQUIRE(hops.size() == 4);
    const Transmission& before = record[hops[1]];
    const Transmission& after = record[hops[2]];
    CHECK(after.sender == netsim::test::Router1);

    const netsim::Result<netsim::EthernetFrame> frame_before =
        netsim::parse_ethernet_frame(before.frame);
    const netsim::Result<netsim::EthernetFrame> frame_after =
        netsim::parse_ethernet_frame(after.frame);
    REQUIRE(frame_before);
    REQUIRE(frame_after);
    CHECK(frame_before.value().header.source != frame_after.value().header.source);
    CHECK(frame_before.value().header.destination != frame_after.value().header.destination);

    const std::optional<netsim::ReceivedIpv4Header> ip_before =
        netsim::frame_ipv4_header(before.frame);
    const std::optional<netsim::ReceivedIpv4Header> ip_after =
        netsim::frame_ipv4_header(after.frame);
    REQUIRE((ip_before && ip_after));
    const netsim::ReceivedIpv4Header one = ip_before.value_or(netsim::ReceivedIpv4Header{});
    const netsim::ReceivedIpv4Header two = ip_after.value_or(netsim::ReceivedIpv4Header{});
    CHECK(one.header.source == netsim::test::PcAAddress);
    CHECK(two.header.source == netsim::test::PcAAddress);
    CHECK(one.header.destination == netsim::test::PcBAddress);
    CHECK(two.header.destination == netsim::test::PcBAddress);
    CHECK(one.header.ttl == 64);
    CHECK(two.header.ttl == 63);
    CHECK(one.checksum != two.checksum);
    // A header with a correct checksum sums to zero (RFC 1071).
    CHECK(netsim::internet_checksum(ip_header_bytes(before)) == 0);
    CHECK(netsim::internet_checksum(ip_header_bytes(after)) == 0);
}

TEST_CASE("version 1: a routing loop ends with time exceeded", "[design][scenario]") {
    const netsim::design::Document doc = netsim::test::routing_loop();
    CHECK(netsim::validate(doc.network).empty());

    const Ipv4Address nowhere = netsim::make_ipv4_address(203, 0, 113, 9);
    const Simulation sim = run_ping(doc, netsim::test::LoopPcA, nowhere, 1);
    const PingRun run = only_ping(sim, netsim::test::LoopPcA);
    REQUIRE(run.probes.size() == 1);
    CHECK(run.probes[0].outcome == PingOutcome::TimeExceeded);

    // The TTL is 64: one transmission from PC-A, then 63 between the routers,
    // and the 64th router to receive it (R-2) drops it.
    const std::span<const Transmission> record = netsim::transmissions(sim);
    std::optional<netsim::PacketId> id;
    for (std::size_t i = 0; i < record.size() && !id; ++i) {
        id = netsim::packet_id(record[i].frame);
    }
    REQUIRE(id.has_value());
    CHECK(netsim::find_packet(record, id.value_or(netsim::PacketId{})).size() == 64);

    const std::string text = netsim::ping_lines(run, netsim::test::PcAAddress);
    CHECK(text.find("From 10.0.0.2 icmp_seq=1 Time to live exceeded\n") != std::string::npos);
}
