// Our switch compared with a real one (ADR-0008): a Linux bridge joining three
// hosts, captured by tools/capture/bridge.sh on each host's cable at the same
// time into tests/data/captures/. A pings B 4 times; C only listens.
//
//     Who sees what  C's cable carries the broadcast ARP request and nothing
//                    else: once the bridge has learned where A and B are, it
//                    sends their frames to them alone
//     Sequence       on A's and B's cables, the same messages in the same order
//                    as our simulation, as in linux_capture_test.cpp
//     Rewriting      every frame is written again byte for byte
//     Table          the bridge's ageing time and what it learned are ours
//
// What is compared, and how, is described in linux_capture.hpp. Differences we
// keep on purpose are listed by name there and in ADR-0012; any other one
// fails the test.

#include <netsim/ethernet.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "linux_capture.hpp"

using netsim::DeviceId;
using netsim::LinkId;
using netsim::PcapCapture;
using netsim::PcapRecord;
using netsim::Result;

namespace {

// One capture per host, made at the same time; the names of the bridge's ports
// to each host, in the order of the switch's interfaces here.
constexpr std::array<const char*, 3> CaptureFiles{
    "bridge-linux-a.pcap",
    "bridge-linux-b.pcap",
    "bridge-linux-c.pcap",
};
constexpr std::array<const char*, 3> PortNames{"sw-a", "sw-b", "sw-c"};
const char* const BridgeSettings = "bridge-linux.txt";

constexpr DeviceId SwitchId{4};

// The bridge's own MAC addresses, which bridge.sh fixes: one per port.
netsim::MacAddress port_mac(std::uint32_t port) {
    netsim::MacAddress mac = linux_capture::MacA;
    mac.bytes[5] = static_cast<std::uint8_t>(0x11 + port);
    return mac;
}

// The scenario of tools/capture/bridge.sh, simulated: hosts A, B and C (ids 1
// to 3) on links 1 to 3 to the switch's ports 0 to 2; A pings B 4 times. The
// simulation is left where Linux's table was read: 10 seconds after the ping.
Result<netsim::Simulation> simulated_bridge() {
    netsim::NetworkConfig config;
    config.devices.push_back(linux_capture::host(1, "a", linux_capture::MacA, linux_capture::IpA));
    config.devices.push_back(linux_capture::host(2, "b", linux_capture::MacB, linux_capture::IpB));
    config.devices.push_back(linux_capture::host(3, "c", linux_capture::MacC, linux_capture::IpC));
    netsim::DeviceConfig bridge;
    bridge.id = SwitchId;
    bridge.kind = netsim::DeviceKind::Switch;
    bridge.name = "br0";
    for (std::uint32_t port = 0; port < PortNames.size(); ++port) {
        bridge.interfaces.push_back({PortNames[port], port_mac(port), std::nullopt});
    }
    config.devices.push_back(bridge);
    for (std::uint32_t i = 0; i < PortNames.size(); ++i) {
        netsim::LinkConfig link;
        link.id = LinkId{i + 1};
        link.a = {DeviceId{i + 1}, 0};
        link.b = {SwitchId, i};
        config.links.push_back(link);
    }

    Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        return created;
    }
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = linux_capture::IpB;
    const Result<void> scheduled = netsim::schedule_command(created.value(), 0, ping);
    if (!scheduled) {
        return scheduled.error();
    }
    netsim::advance_until(created.value(), 13 * netsim::Second, 1'000'000);
    return created;
}

// What host `index` (0 is A) saw on its interface in the simulation, as
// tcpdump on that host's veth did: sent frames at their start, received ones at
// their arrival.
std::vector<PcapRecord> simulated_cable(const netsim::Simulation& sim, std::uint32_t index) {
    return netsim::capture_interface(netsim::transmissions(sim), sim.config, DeviceId{index + 1},
                                     0);
}

std::string read_settings() {
    const std::vector<std::uint8_t> bytes = linux_capture::read_data_file(BridgeSettings);
    return {bytes.begin(), bytes.end()};
}

// The word after `name` in `ip -d link show` output, such as the "30000" of
// "ageing_time 30000"; empty when it is not there.
std::string setting(const std::string& settings, const std::string& name) {
    std::istringstream words{settings};
    std::string word;
    while (words >> word) {
        if (word == name && words >> word) {
            return word;
        }
    }
    return {};
}

// The addresses the bridge learned, from `bridge fdb show`: one "MAC port"
// line each, in the order Linux listed them. Permanent entries are the
// bridge's own addresses, never learned, so they are left out.
std::vector<std::string> learned_entries(const std::string& settings) {
    std::vector<std::string> entries;
    std::istringstream lines{settings};
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream words{line};
        std::string mac;
        std::string dev;
        std::string port;
        words >> mac >> dev >> port;
        const bool learned = netsim::parse_mac_address(mac).has_value() && dev == "dev" &&
                             line.find("master br0") != std::string::npos &&
                             line.find("permanent") == std::string::npos;
        if (learned) {
            mac += ' ';
            mac += port;
            entries.push_back(mac);
        }
    }
    return entries;
}

void check_same_messages(const std::vector<std::string>& real,
                         const std::vector<std::string>& ours) {
    for (std::size_t i = 0; i < std::max(real.size(), ours.size()); ++i) {
        INFO("message " << i + 1);
        const std::string none = "(none)";
        CHECK((i < real.size() ? real[i] : none) == (i < ours.size() ? ours[i] : none));
    }
}

} // namespace

TEST_CASE("Linux bridge: every captured frame is written again byte for byte", "[linux]") {
    for (const char* file : CaptureFiles) {
        INFO(file);
        const Result<PcapCapture> capture = linux_capture::read_capture(file);
        INFO((capture ? "" : capture.error().message));
        REQUIRE(capture.has_value());
        const std::vector<PcapRecord>& records = capture.value().records;
        REQUIRE(!records.empty());

        for (std::size_t i = 0; i < records.size(); ++i) {
            INFO("frame " << i + 1 << ": " << linux_capture::describe(records[i]));
            const Result<std::vector<std::uint8_t>> rewritten =
                linux_capture::rewrite(records[i].data);
            INFO((rewritten ? "" : rewritten.error().message));
            REQUIRE(rewritten.has_value());
            const std::vector<std::uint8_t>& ours = rewritten.value();
            const std::vector<std::uint8_t>& real = records[i].data;
            // A veth pair and a bridge do not pad: ARP frames are 42 bytes
            // there, 60 here.
            REQUIRE(ours.size() >= real.size());
            CHECK(std::equal(real.begin(), real.end(), ours.begin()));
        }
    }
}

TEST_CASE("Linux bridge: C sees only the broadcast ARP request", "[linux]") {
    const Result<PcapCapture> capture = linux_capture::read_capture(CaptureFiles[2]);
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    const std::vector<PcapRecord>& real = capture.value().records;
    REQUIRE(!real.empty());

    // Every frame on C's cable is a broadcast ARP request from A: no unicast
    // frame between A and B, which the bridge sent to their ports alone.
    for (const PcapRecord& record : real) {
        INFO(linux_capture::describe(record));
        const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
        REQUIRE(frame.has_value());
        CHECK(netsim::is_broadcast(frame.value().header.destination));
        CHECK(frame.value().header.source == linux_capture::MacA);
        CHECK(frame.value().header.ether_type == netsim::EtherTypeArp);
    }

    const Result<netsim::Simulation> sim = simulated_bridge();
    INFO((sim ? "" : sim.error().message));
    REQUIRE(sim.has_value());
    check_same_messages(linux_capture::describe_all(real),
                        linux_capture::describe_all(simulated_cable(sim.value(), 2)));
}

TEST_CASE("Linux bridge: A and B see the same messages in the same order", "[linux]") {
    const Result<netsim::Simulation> sim = simulated_bridge();
    INFO((sim ? "" : sim.error().message));
    REQUIRE(sim.has_value());

    for (std::uint32_t host = 0; host < 2; ++host) {
        INFO(CaptureFiles[host]);
        const Result<PcapCapture> capture = linux_capture::read_capture(CaptureFiles[host]);
        INFO((capture ? "" : capture.error().message));
        REQUIRE(capture.has_value());
        std::vector<PcapRecord> real = capture.value().records;
        const std::vector<PcapRecord> ours = simulated_cable(sim.value(), host);
        REQUIRE(!ours.empty());

        // The only difference we keep (ADR-0012): B re-checks A once, and the
        // bridge carries that over A's and B's cables. Exactly one: if the
        // capture is made again and holds none, the test must be updated.
        CHECK(linux_capture::remove_unicast_arp_rechecks(real) == 1);
        check_same_messages(linux_capture::describe_all(real), linux_capture::describe_all(ours));
    }
}

TEST_CASE("Linux bridge: values that change on every run follow the same rules", "[linux]") {
    const Result<netsim::Simulation> sim = simulated_bridge();
    INFO((sim ? "" : sim.error().message));
    REQUIRE(sim.has_value());

    for (std::uint32_t host = 0; host < 2; ++host) {
        INFO(CaptureFiles[host]);
        const Result<PcapCapture> capture = linux_capture::read_capture(CaptureFiles[host]);
        INFO((capture ? "" : capture.error().message));
        REQUIRE(capture.has_value());
        CHECK(linux_capture::rule_problems(capture.value().records) == std::string{});
        CHECK(linux_capture::rule_problems(simulated_cable(sim.value(), host)) == std::string{});
    }
}

TEST_CASE("Linux bridge: its ageing time is ours", "[linux]") {
    const std::string settings = read_settings();
    REQUIRE(!settings.empty());
    // `ip -d link show` gives the ageing time in hundredths of a second.
    const std::string ageing = setting(settings, "ageing_time");
    INFO("ageing_time " << ageing);
    REQUIRE(!ageing.empty());
    CHECK(std::stoull(ageing) * 10 * netsim::Millisecond == netsim::SwitchAgeingTime);
}

TEST_CASE("Linux bridge: it learned what our switch learned", "[linux]") {
    const std::vector<std::string> real = learned_entries(read_settings());
    REQUIRE(!real.empty());

    const Result<netsim::Simulation> sim = simulated_bridge();
    INFO((sim ? "" : sim.error().message));
    REQUIRE(sim.has_value());
    const std::vector<netsim::SwitchEntry> table =
        netsim::switch_table(sim.value(), SwitchId).value_or(std::vector<netsim::SwitchEntry>{});
    std::vector<std::string> ours;
    ours.reserve(table.size());
    for (const netsim::SwitchEntry& entry : table) {
        std::string line = netsim::to_string(entry.mac);
        line += ' ';
        line += PortNames.at(entry.port);
        ours.push_back(line);
    }

    // Both lists are sorted here: Linux lists its table in its own order.
    std::vector<std::string> sorted_real = real;
    std::ranges::sort(sorted_real);
    std::ranges::sort(ours);
    CHECK(sorted_real == ours);
}
