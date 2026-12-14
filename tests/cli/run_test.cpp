#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "arguments.hpp"
#include "run.hpp"

using netsim::Ipv4Address;
using netsim::PingOutcome;
using netsim::PingProbe;
using netsim::PingRun;
using netsim::cli::RunOptions;
using netsim::cli::RunReport;

namespace {

constexpr Ipv4Address Pc1Address = netsim::make_ipv4_address(192, 168, 1, 10);
constexpr Ipv4Address Pc2Address = netsim::make_ipv4_address(192, 168, 1, 20);

// PC-1 (192.168.1.10/24) and PC-2 (192.168.1.20/24) on one cable.
netsim::design::Document two_hosts() {
    netsim::design::Document doc;
    const netsim::DeviceId pc1 = netsim::design::add_host(doc, {0.0f, 0.0f});
    const netsim::DeviceId pc2 = netsim::design::add_host(doc, {200.0f, 0.0f});
    const netsim::Result<netsim::LinkId> cable = netsim::design::connect(doc, pc1, pc2);
    static_cast<void>(cable);
    // No edit operation sets an address yet (#30): set them directly.
    doc.network.devices[0].interfaces[0].ipv4 = netsim::Ipv4Prefix{Pc1Address, 24};
    doc.network.devices[1].interfaces[0].ipv4 = netsim::Ipv4Prefix{Pc2Address, 24};
    return doc;
}

RunOptions ping(Ipv4Address destination, std::uint32_t count) {
    RunOptions options;
    options.design_path = "lab.json";
    options.ping = netsim::cli::PingRequest{"PC-1", destination};
    options.count = count;
    return options;
}

std::size_t line_count(const std::string& text) {
    std::size_t lines = 0;
    for (const char c : text) {
        if (c == '\n') {
            ++lines;
        }
    }
    return lines;
}

PingProbe reply(std::uint16_t sequence, netsim::SimTime sent, netsim::SimTime round_trip) {
    PingProbe probe;
    probe.sequence = sequence;
    probe.sent_time = sent;
    probe.outcome = PingOutcome::Reply;
    probe.outcome_time = sent + round_trip;
    probe.reply_ttl = 64;
    return probe;
}

PingProbe no_reply(std::uint16_t sequence, netsim::SimTime sent) {
    PingProbe probe;
    probe.sequence = sequence;
    probe.sent_time = sent;
    probe.outcome = PingOutcome::NoReply;
    probe.outcome_time = sent + netsim::PingTimeout;
    return probe;
}

PingRun ping_run(std::vector<PingProbe> probes) {
    PingRun run;
    run.destination = Pc2Address;
    run.count = static_cast<std::uint32_t>(probes.size());
    run.data_size = netsim::PingDefaultDataSize;
    run.probes = std::move(probes);
    return run;
}

} // namespace

TEST_CASE("a ping that gets every reply prints its frames and exits with 0", "[cli][run]") {
    const RunReport report = netsim::cli::run_design(two_hosts(), ping(Pc2Address, 4));

    CHECK(report.exit_code == netsim::cli::ExitSuccess);
    CHECK(report.errors.empty());
    // 2 ARP frames, 4 requests, 4 replies; a blank line; PING, 4 replies, a
    // blank line and 3 lines of statistics.
    CHECK(line_count(report.output) == 10 + 1 + 1 + 4 + 1 + 3);
    CHECK(
        report.output.starts_with("    1 0.000000000 02:00:00:00:01:00 -> ff:ff:ff:ff:ff:ff ARP"));
    CHECK(report.output.find("4 packets transmitted, 4 received, 0% packet loss, time 3000ms\n") !=
          std::string::npos);

    const netsim::Result<netsim::PcapCapture> capture = netsim::read_pcap(report.pcap);
    REQUIRE(capture);
    CHECK(capture.value().records.size() == 10);
}

TEST_CASE("the same run gives the same report", "[cli][run]") {
    const RunReport first = netsim::cli::run_design(two_hosts(), ping(Pc2Address, 3));
    const RunReport second = netsim::cli::run_design(two_hosts(), ping(Pc2Address, 3));
    CHECK(first.output == second.output);
    CHECK(first.pcap == second.pcap);
}

TEST_CASE("a ping to nobody exits with 1", "[cli][run]") {
    const RunReport report =
        netsim::cli::run_design(two_hosts(), ping(netsim::make_ipv4_address(192, 168, 1, 30), 1));

    CHECK(report.exit_code == netsim::cli::ExitNoReply);
    CHECK(report.output.find("From 192.168.1.10 icmp_seq=1 Destination Host Unreachable\n") !=
          std::string::npos);
    CHECK(report.output.find("1 packets transmitted, 0 received, +1 errors, 100% packet loss") !=
          std::string::npos);
}

TEST_CASE("a run without a ping sends nothing", "[cli][run]") {
    RunOptions options;
    options.design_path = "lab.json";
    const RunReport report = netsim::cli::run_design(two_hosts(), options);
    CHECK(report.exit_code == netsim::cli::ExitSuccess);
    CHECK(report.output.empty());
    const netsim::Result<netsim::PcapCapture> capture = netsim::read_pcap(report.pcap);
    REQUIRE(capture);
    CHECK(capture.value().records.empty());
}

TEST_CASE("a design or a ping that cannot run exits with 2", "[cli][run]") {
    SECTION("no device has the name") {
        RunOptions options = ping(Pc2Address, 1);
        options.ping = netsim::cli::PingRequest{"PC-9", Pc2Address};
        const RunReport report = netsim::cli::run_design(two_hosts(), options);
        CHECK(report.exit_code == netsim::cli::ExitBadInput);
        CHECK(report.errors == "error: --ping: no device is named \"PC-9\"\n");
        CHECK(report.output.empty());
    }
    SECTION("two devices have the name") {
        netsim::design::Document doc = two_hosts();
        // rename_device refuses this; a file edited by hand may still hold it.
        doc.network.devices[1].name = "PC-1";
        const RunReport report = netsim::cli::run_design(doc, ping(Pc2Address, 1));
        CHECK(report.exit_code == netsim::cli::ExitBadInput);
        CHECK(report.errors.find("2 devices are named \"PC-1\"") != std::string::npos);
    }
    SECTION("the network has an error") {
        netsim::design::Document doc = two_hosts();
        doc.network.devices[1].interfaces[0].ipv4 =
            netsim::Ipv4Prefix{netsim::make_ipv4_address(0, 0, 0, 0), 24};
        const RunReport report = netsim::cli::run_design(doc, ping(Pc2Address, 1));
        CHECK(report.exit_code == netsim::cli::ExitBadInput);
        CHECK(report.errors.starts_with("error: "));
        CHECK(report.output.empty());
    }
    SECTION("the pinging host has no address") {
        netsim::design::Document doc = two_hosts();
        doc.network.devices[0].interfaces[0].ipv4.reset();
        const RunReport report = netsim::cli::run_design(doc, ping(Pc2Address, 1));
        // Linux says "Network is unreachable": no route, no packet.
        CHECK(report.exit_code != netsim::cli::ExitSuccess);
    }
}

TEST_CASE("ping results follow Linux's ping", "[cli][run]") {
    using netsim::Microsecond;
    using netsim::Second;

    SECTION("reply times are rounded as iputils rounds them") {
        const PingRun run = ping_run({
            reply(1, 0, 999 * Microsecond),
            reply(2, 1 * Second, 1'234 * Microsecond),
            reply(3, 2 * Second, 12'345 * Microsecond),
            reply(4, 3 * Second, 123'456 * Microsecond),
        });
        const std::string expected =
            "PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.\n"
            "64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.999 ms\n"
            "64 bytes from 192.168.1.20: icmp_seq=2 ttl=64 time=1.23 ms\n"
            "64 bytes from 192.168.1.20: icmp_seq=3 ttl=64 time=12.3 ms\n"
            "64 bytes from 192.168.1.20: icmp_seq=4 ttl=64 time=123 ms\n"
            "\n"
            "--- 192.168.1.20 ping statistics ---\n"
            "4 packets transmitted, 4 received, 0% packet loss, time 3123ms\n"
            "rtt min/avg/max/mdev = 0.999/34.508/123.456/51.558 ms\n";
        CHECK(netsim::cli::ping_report(run, Pc1Address) == expected);
    }
    SECTION("loss is printed like C's %g") {
        const PingRun one_lost = ping_run({
            reply(1, 0, 1'000 * Microsecond),
            reply(2, 1 * Second, 3'000 * Microsecond),
            no_reply(3, 2 * Second),
        });
        const std::string text = netsim::cli::ping_report(one_lost, Pc1Address);
        CHECK(text.find("3 packets transmitted, 2 received, 33.3333% packet loss, time 12000ms\n"
                        "rtt min/avg/max/mdev = 1.000/2.000/3.000/1.000 ms\n") !=
              std::string::npos);

        const PingRun two_lost = ping_run({
            reply(1, 0, 1'000 * Microsecond),
            no_reply(2, 1 * Second),
            no_reply(3, 2 * Second),
        });
        CHECK(netsim::cli::ping_report(two_lost, Pc1Address).find("66.6667% packet loss") !=
              std::string::npos);

        std::vector<PingProbe> probes;
        for (std::uint32_t i = 1; i <= netsim::PingMaxCount; ++i) {
            const netsim::SimTime sent = (i - 1) * Second;
            probes.push_back(i == 1 ? no_reply(1, sent)
                                    : reply(static_cast<std::uint16_t>(i), sent, Microsecond));
        }
        CHECK(netsim::cli::ping_report(ping_run(probes), Pc1Address)
                  .find(", 0.0015259% packet loss") != std::string::npos);
    }
    SECTION("no reply at all prints no rtt line") {
        const std::string text = netsim::cli::ping_report(ping_run({no_reply(1, 0)}), Pc1Address);
        CHECK(
            text.ends_with("1 packets transmitted, 0 received, 100% packet loss, time 10000ms\n"));
    }
}
