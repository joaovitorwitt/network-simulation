// Our router compared with a real one (ADR-0008): a Linux router between two
// subnets, and two of them sending a packet round in a loop, captured by
// tools/capture/router.sh into tests/data/captures/router-linux-*.pcap, on the
// two sides of the first router.
//
//     Scenario   on each side, the same messages in the same order as our
//                simulation, field by field (linux_capture.hpp)
//     Rewriting  every captured frame is written again byte for byte
//     Forwarding between the two sides only the MAC addresses, the TTL and the
//                header checksum change, updated as we update it
//     Timing     ARP asks three times, a second apart, then every waiting
//                packet gets its host unreachable at once
//
// Differences we keep on purpose are in ADR-0012: the router here sends no ICMP
// redirects (the script turns them off), and the identification of each IP
// packet is not compared.

#include <netsim/checksum.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "linux_capture.hpp"

using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::Ipv4Address;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::PcapCapture;
using netsim::PcapRecord;
using netsim::Result;
using netsim::SimTime;

namespace {

// The addresses of tools/capture/router.sh.
constexpr MacAddress MacR1Eth0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF0}};
constexpr MacAddress MacR1Eth1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF1}};
constexpr MacAddress MacR2Eth0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF2}};
constexpr MacAddress MacR2Eth1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF3}};
constexpr Ipv4Address IpA = linux_capture::IpA;
constexpr Ipv4Address IpB = make_ipv4_address(198, 51, 100, 1);
constexpr Ipv4Address IpR1Eth0 = make_ipv4_address(192, 0, 2, 254);
constexpr Ipv4Address IpR1Eth1 = make_ipv4_address(198, 51, 100, 254);
constexpr Ipv4Address IpR1Middle = make_ipv4_address(203, 0, 113, 1);
constexpr Ipv4Address IpR2Middle = make_ipv4_address(203, 0, 113, 2);

constexpr DeviceId PcA{1};
constexpr DeviceId R1{2};
constexpr DeviceId PcB{3}; // R2 in the loop

// One ping from A, as the script runs it.
struct Scenario {
    const char* name = "";
    Ipv4Address destination;
    std::uint32_t count = 4;
    std::uint8_t ttl = 64;
    std::size_t data_size = netsim::PingDefaultDataSize;
    bool b_has_gateway = true;
    bool loop = false;
};

constexpr std::array<Scenario, 8> Scenarios{
    Scenario{.name = "ping", .destination = IpB},
    Scenario{.name = "ttl", .destination = IpB, .ttl = 1},
    Scenario{.name = "ttl-big", .destination = IpB, .count = 1, .ttl = 1, .data_size = 1000},
    Scenario{.name = "noroute", .destination = make_ipv4_address(203, 0, 113, 9)},
    Scenario{.name = "absent", .destination = make_ipv4_address(198, 51, 100, 99), .count = 3},
    Scenario{.name = "own", .destination = IpR1Eth1},
    Scenario{.name = "nogateway", .destination = IpB, .b_has_gateway = false},
    Scenario{.name = "loop", .destination = IpB, .count = 1, .loop = true},
};

DeviceConfig router(DeviceId id, std::string name, netsim::InterfaceConfig eth0,
                    netsim::InterfaceConfig eth1) {
    DeviceConfig device;
    device.id = id;
    device.kind = netsim::DeviceKind::Router;
    device.name = std::move(name);
    device.interfaces.push_back(std::move(eth0));
    device.interfaces.push_back(std::move(eth1));
    return device;
}

netsim::LinkConfig cable(std::uint32_t id, netsim::LinkEndpoint a, netsim::LinkEndpoint b) {
    netsim::LinkConfig link;
    link.id = netsim::LinkId{id};
    link.a = a;
    link.b = b;
    return link;
}

netsim::NetworkConfig network(const Scenario& scenario) {
    netsim::NetworkConfig config;
    DeviceConfig a = linux_capture::host(PcA.value, "a", linux_capture::MacA, IpA);
    a.default_gateway = IpR1Eth0;
    config.devices.push_back(a);

    const Ipv4Address r1_eth1 = scenario.loop ? IpR1Middle : IpR1Eth1;
    DeviceConfig r1 = router(R1, "r1", {"eth0", MacR1Eth0, netsim::Ipv4Prefix{IpR1Eth0, 24}},
                             {"eth1", MacR1Eth1, netsim::Ipv4Prefix{r1_eth1, 24}});
    const netsim::Ipv4Prefix subnet_a{make_ipv4_address(192, 0, 2, 0), 24};
    const netsim::Ipv4Prefix subnet_b{make_ipv4_address(198, 51, 100, 0), 24};
    if (scenario.loop) {
        r1.routes.push_back({subnet_b, IpR2Middle});
        // R2 has one cable on Linux; ours needs two interfaces.
        DeviceConfig r2 = router(PcB, "r2", {"eth0", MacR2Eth0, netsim::Ipv4Prefix{IpR2Middle, 24}},
                                 {"eth1", MacR2Eth1, std::nullopt});
        r2.routes.push_back({subnet_a, IpR1Middle});
        r2.routes.push_back({subnet_b, IpR1Middle});
        config.devices.push_back(r1);
        config.devices.push_back(r2);
    } else {
        DeviceConfig b = linux_capture::host(PcB.value, "b", linux_capture::MacB, IpB);
        if (scenario.b_has_gateway) {
            b.default_gateway = IpR1Eth1;
        }
        config.devices.push_back(r1);
        config.devices.push_back(b);
    }
    config.links.push_back(cable(1, {PcA, 0}, {R1, 0}));
    config.links.push_back(cable(2, {R1, 1}, {PcB, 0}));
    return config;
}

// What the two tcpdumps of a scenario would see in our simulation.
struct Sides {
    std::vector<PcapRecord> a;     // on A's eth0
    std::vector<PcapRecord> other; // on B's eth0, or on R1's eth1 in the loop
};

// Empty if the simulation refuses the scenario.
Sides simulate(const Scenario& scenario) {
    const netsim::NetworkConfig config = network(scenario);
    Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        return {};
    }
    netsim::Simulation& sim = created.value();
    netsim::StartPing ping;
    ping.device = PcA;
    ping.destination = scenario.destination;
    ping.count = scenario.count;
    ping.ttl = scenario.ttl;
    ping.data_size = scenario.data_size;
    if (!netsim::schedule_command(sim, 0, ping)) {
        return {};
    }
    netsim::advance_until(sim, 30 * netsim::Second, 1'000'000);

    Sides sides;
    sides.a = netsim::capture_interface(netsim::transmissions(sim), config, PcA, 0);
    sides.other = netsim::capture_interface(netsim::transmissions(sim), config,
                                            scenario.loop ? R1 : PcB, scenario.loop ? 1 : 0);
    return sides;
}

std::string file_name(const Scenario& scenario, const char* side) {
    std::string name = "router-linux-";
    name += scenario.name;
    name += '-';
    name += side;
    name += ".pcap";
    return name;
}

// The records of a real capture; empty, with a failed check, if unreadable.
std::vector<PcapRecord> real_records(const std::string& name) {
    Result<PcapCapture> capture = linux_capture::read_capture(name);
    INFO(name << ": " << (capture ? "" : capture.error().message));
    CHECK(capture.has_value());
    return capture ? std::move(capture.value().records) : std::vector<PcapRecord>{};
}

void check_same_messages(const std::string& name, const std::vector<PcapRecord>& ours) {
    const std::vector<std::string> real = linux_capture::describe_all(real_records(name));
    const std::vector<std::string> simulated = linux_capture::describe_all(ours);
    for (std::size_t i = 0; i < std::max(real.size(), simulated.size()); ++i) {
        INFO(name << ", message " << i + 1);
        const std::string none = "(none)";
        CHECK((i < real.size() ? real[i] : none) == (i < simulated.size() ? simulated[i] : none));
    }
}

const char* other_side(const Scenario& scenario) {
    return scenario.loop ? "m" : "b";
}

// Whether the record is an IPv4 frame with this source MAC address.
bool is_ipv4_from(const PcapRecord& record, const MacAddress& source) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
    return frame && frame.value().header.ether_type == netsim::EtherTypeIpv4 &&
           frame.value().header.source == source;
}

// The IPv4 packets of a capture sent by this MAC address, without the Ethernet
// header.
std::vector<std::vector<std::uint8_t>> packets_from(const std::vector<PcapRecord>& records,
                                                    const MacAddress& source) {
    std::vector<std::vector<std::uint8_t>> packets;
    for (const PcapRecord& record : records) {
        if (is_ipv4_from(record, source)) {
            packets.emplace_back(record.data.begin() + netsim::EthernetHeaderSize,
                                 record.data.end());
        }
    }
    return packets;
}

// What a router does to a packet it forwards: one hop less, and the checksum
// updated for it (RFC 1624).
std::vector<std::uint8_t> forwarded(std::vector<std::uint8_t> packet) {
    const auto word = [&packet](std::size_t offset) {
        return static_cast<std::uint16_t>((unsigned{packet[offset]} << 8U) | packet[offset + 1]);
    };
    const std::uint16_t old_word = word(8);
    packet[8] = static_cast<std::uint8_t>(packet[8] - 1U);
    const std::uint16_t checksum = netsim::update_internet_checksum(word(10), old_word, word(8));
    packet[10] = static_cast<std::uint8_t>(unsigned{checksum} >> 8U);
    packet[11] = static_cast<std::uint8_t>(checksum & 0xFFU);
    return packet;
}

// The times of the frames whose description contains `text`.
std::vector<SimTime> times_of(const std::vector<PcapRecord>& records, const std::string& text) {
    std::vector<SimTime> times;
    for (const PcapRecord& record : records) {
        if (linux_capture::describe(record).find(text) != std::string::npos) {
            times.push_back(record.time);
        }
    }
    return times;
}

// Three ARP requests a second apart, then, a second after the last, an error
// for each of the three waiting requests. Linux's timers run a little late.
void check_arp_timing(const std::vector<PcapRecord>& a, const std::vector<PcapRecord>& b) {
    constexpr SimTime Late = 100 * netsim::Millisecond;
    const std::vector<SimTime> requests = times_of(b, "ARP request");
    const std::vector<SimTime> errors = times_of(a, "ICMP error type 3 code 1");
    REQUIRE(requests.size() == 3);
    REQUIRE(errors.size() == 3);
    CHECK(requests[1] - requests[0] >= netsim::Second);
    CHECK(requests[1] - requests[0] < netsim::Second + Late);
    CHECK(requests[2] - requests[1] >= netsim::Second);
    CHECK(requests[2] - requests[1] < netsim::Second + Late);
    // A's side and B's side of the same router, so one clock.
    CHECK(errors[0] - requests[2] >= netsim::Second - netsim::Millisecond);
    CHECK(errors[0] - requests[2] < netsim::Second + Late);
    CHECK(errors[2] - errors[0] < netsim::Millisecond);
}

} // namespace

TEST_CASE("Linux router: the simulation sends the same messages on both sides", "[linux]") {
    for (const Scenario& scenario : Scenarios) {
        INFO("scenario " << scenario.name);
        const Sides ours = simulate(scenario);
        REQUIRE(!ours.a.empty());
        check_same_messages(file_name(scenario, "a"), ours.a);
        check_same_messages(file_name(scenario, other_side(scenario)), ours.other);
    }
}

TEST_CASE("Linux router: every captured frame is written again byte for byte", "[linux]") {
    for (const Scenario& scenario : Scenarios) {
        for (const char* side : {"a", other_side(scenario)}) {
            const std::string name = file_name(scenario, side);
            for (const PcapRecord& record : real_records(name)) {
                INFO(name << ": " << linux_capture::describe(record));
                const Result<std::vector<std::uint8_t>> rewritten =
                    linux_capture::rewrite(record.data);
                INFO((rewritten ? "" : rewritten.error().message));
                REQUIRE(rewritten.has_value());
                const std::vector<std::uint8_t>& ours = rewritten.value();
                // We pad short frames to 60 bytes; a veth pair does not.
                REQUIRE(ours.size() >= record.data.size());
                CHECK(std::equal(record.data.begin(), record.data.end(), ours.begin()));
            }
        }
    }
}

TEST_CASE("Linux router: forwarding changes only the TTL and the checksum", "[linux]") {
    const std::vector<PcapRecord> a = real_records("router-linux-ping-a.pcap");
    const std::vector<PcapRecord> b = real_records("router-linux-ping-b.pcap");

    // Requests go from A's side to B's, replies the other way.
    const auto requests = packets_from(a, linux_capture::MacA);
    const auto replies = packets_from(b, linux_capture::MacB);
    const auto requests_out = packets_from(b, MacR1Eth1);
    const auto replies_out = packets_from(a, MacR1Eth0);
    REQUIRE(requests.size() == 4);
    REQUIRE(replies.size() == 4);
    REQUIRE(requests_out.size() == 4);
    REQUIRE(replies_out.size() == 4);
    for (std::size_t i = 0; i < requests.size(); ++i) {
        INFO("ping " << i + 1);
        CHECK(forwarded(requests[i]) == requests_out[i]);
        CHECK(forwarded(replies[i]) == replies_out[i]);
    }
}

TEST_CASE("Linux router: ARP gives up after three requests, a second apart", "[linux]") {
    const Scenario absent = Scenarios[4];
    REQUIRE(std::string{absent.name} == "absent");
    check_arp_timing(real_records(file_name(absent, "a")), real_records(file_name(absent, "b")));
    const Sides ours = simulate(absent);
    check_arp_timing(ours.a, ours.other);
}

TEST_CASE("Linux router: the ping across it follows the same rules", "[linux]") {
    for (const char* side : {"a", "b"}) {
        CHECK(linux_capture::rule_problems(real_records(file_name(Scenarios[0], side))) ==
              std::string{});
    }
    const Sides ours = simulate(Scenarios[0]);
    CHECK(linux_capture::rule_problems(ours.a) == std::string{});
    CHECK(linux_capture::rule_problems(ours.other) == std::string{});
}
