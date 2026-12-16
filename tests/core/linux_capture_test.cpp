// Our bytes compared with a real Linux network stack (ADR-0008): a ping between
// two Linux hosts, captured by tools/capture/ping.sh into tests/data/captures/.
// What is compared, and how, is described in linux_capture.hpp.
//
// Differences we keep on purpose are listed by name there and in ADR-0012; any
// other one fails the test.

#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "linux_capture.hpp"

using linux_capture::describe;
using netsim::DeviceId;
using netsim::PcapCapture;
using netsim::PcapRecord;
using netsim::Result;

namespace {

const char* const LinuxPingCapture = "ping-linux.pcap";

// The scenario of tools/capture/ping.sh, simulated: A pings B 4 times.
// Empty if the simulation refuses it.
std::vector<PcapRecord> simulated_capture() {
    netsim::NetworkConfig config;
    config.devices.push_back(linux_capture::host(1, "a", linux_capture::MacA, linux_capture::IpA));
    config.devices.push_back(linux_capture::host(2, "b", linux_capture::MacB, linux_capture::IpB));
    netsim::LinkConfig link;
    link.id = netsim::LinkId{1};
    link.a = {DeviceId{1}, 0};
    link.b = {DeviceId{2}, 0};
    config.links.push_back(link);

    Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        return {};
    }
    netsim::Simulation& sim = created.value();
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = linux_capture::IpB;
    if (!netsim::schedule_command(sim, 0, ping)) {
        return {};
    }
    netsim::advance_until(sim, 20 * netsim::Second, 1'000'000);
    return netsim::capture_all_links(netsim::transmissions(sim));
}

} // namespace

TEST_CASE("Linux ping: every captured frame is written again byte for byte", "[linux]") {
    const Result<PcapCapture> capture = linux_capture::read_capture(LinuxPingCapture);
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    const std::vector<PcapRecord>& records = capture.value().records;
    REQUIRE(!records.empty());

    for (std::size_t i = 0; i < records.size(); ++i) {
        INFO("frame " << i + 1 << ": " << describe(records[i]));
        const Result<std::vector<std::uint8_t>> rewritten = linux_capture::rewrite(records[i].data);
        INFO((rewritten ? "" : rewritten.error().message));
        REQUIRE(rewritten.has_value());
        const std::vector<std::uint8_t>& ours = rewritten.value();
        const std::vector<std::uint8_t>& real = records[i].data;

        // A veth pair does not pad: ARP frames are 42 bytes there, 60 here.
        REQUIRE(ours.size() >= real.size());
        CHECK(std::equal(real.begin(), real.end(), ours.begin()));
        if (ours.size() > real.size()) {
            CHECK(ours.size() == netsim::EthernetMinFrameSize);
            CHECK(std::all_of(ours.begin() + static_cast<std::ptrdiff_t>(real.size()), ours.end(),
                              [](std::uint8_t byte) { return byte == 0; }));
        }
    }
}

TEST_CASE("Linux ping: the simulation sends the same messages in the same order", "[linux]") {
    const Result<PcapCapture> capture = linux_capture::read_capture(LinuxPingCapture);
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    std::vector<PcapRecord> real = capture.value().records;
    const std::vector<PcapRecord> ours = simulated_capture();
    REQUIRE(!ours.empty());

    // The only difference we keep (ADR-0012). Exactly one: if the capture is
    // made again and holds none, the test must be updated, not pass blindly.
    CHECK(linux_capture::remove_unicast_arp_rechecks(real) == 1);

    const std::vector<std::string> real_messages = linux_capture::describe_all(real);
    const std::vector<std::string> our_messages = linux_capture::describe_all(ours);
    for (std::size_t i = 0; i < std::max(real_messages.size(), our_messages.size()); ++i) {
        INFO("message " << i + 1);
        const std::string none = "(none)";
        CHECK((i < real_messages.size() ? real_messages[i] : none) ==
              (i < our_messages.size() ? our_messages[i] : none));
    }
}

TEST_CASE("Linux ping: values that change on every run follow the same rules", "[linux]") {
    const Result<PcapCapture> capture = linux_capture::read_capture(LinuxPingCapture);
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    CHECK(linux_capture::rule_problems(capture.value().records) == std::string{});

    const std::vector<PcapRecord> ours = simulated_capture();
    REQUIRE(!ours.empty());
    CHECK(linux_capture::rule_problems(ours) == std::string{});
}

TEST_CASE("Linux ping: the rules notice a reply whose data differs", "[linux]") {
    std::vector<PcapRecord> ours = simulated_capture();
    REQUIRE(!ours.empty());
    // The last frame is the fourth reply: change the last byte of its data and
    // fix the ICMP checksum, so that only the data rule can notice.
    PcapRecord& reply = ours.back();
    REQUIRE(describe(reply).find("echo reply sequence 4") != std::string::npos);
    reply.data.back() = static_cast<std::uint8_t>(reply.data.back() + 1);
    constexpr std::size_t IcmpOffset = netsim::EthernetHeaderSize + netsim::Ipv4HeaderSize;
    const std::span<std::uint8_t> icmp = std::span{reply.data}.subspan(IcmpOffset);
    netsim::store_u16(icmp, 2, 0);
    netsim::store_u16(icmp, 2, netsim::internet_checksum(icmp));

    CHECK(linux_capture::rule_problems(ours) ==
          "frame 10: reply data differs from its request's\n");
}
