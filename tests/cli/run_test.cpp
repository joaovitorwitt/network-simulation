#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

#include "arguments.hpp"
#include "run.hpp"

using netsim::Ipv4Address;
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
    const netsim::Result<void> pc1_address =
        netsim::design::set_interface_ipv4(doc, pc1, 0, netsim::Ipv4Prefix{Pc1Address, 24});
    const netsim::Result<void> pc2_address =
        netsim::design::set_interface_ipv4(doc, pc2, 0, netsim::Ipv4Prefix{Pc2Address, 24});
    // If any of these failed, the tests below fail too.
    static_cast<void>(cable);
    static_cast<void>(pc1_address);
    static_cast<void>(pc2_address);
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
