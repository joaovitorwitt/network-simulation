// Writes the pcap files that the tshark tests read (tests/CMakeLists.txt):
//
//     write_test_captures <folder>
//
//     ping.pcap                  two hosts, one cable, a ping of 4 requests
//     ping-bad-ip-checksum.pcap   the same, with the first IPv4 header checksum broken
//     ping-bad-icmp-checksum.pcap the same, with the first ICMP checksum broken
//     bridge-a.pcap, -b, -c       hosts A, B and C on a switch, A pings B 4 times:
//                                 what each host's interface saw
//     icmp-errors.pcap           A, a router and B: one of each ICMP error, on A's
//                                 interface
//
// The broken files prove that the tshark check notices a bad checksum: their
// tests expect exactly one problem frame.
//
// The core produces bytes and never touches files (ADR-0010); writing them is
// this program's job. Exit status 0 when every file was written.

#include <netsim/ethernet.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::Ipv4Address;
using netsim::MacAddress;
using netsim::PcapRecord;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr Ipv4Address IpA = netsim::make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = netsim::make_ipv4_address(192, 0, 2, 2);
constexpr MacAddress MacC{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x03}};
constexpr Ipv4Address IpC = netsim::make_ipv4_address(192, 0, 2, 3);

// Where the checksums sit in a frame: 14 bytes of Ethernet header, then the
// IPv4 header (checksum at 10), then ICMP (checksum at 2) after 20 bytes.
constexpr std::size_t IpChecksumOffset = netsim::EthernetHeaderSize + 10;
constexpr std::size_t IcmpChecksumOffset = netsim::EthernetHeaderSize + 20 + 2;

DeviceConfig host(std::uint32_t id, std::string name, MacAddress mac, Ipv4Address ip) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = netsim::DeviceKind::Host;
    device.name = std::move(name);
    device.interfaces.push_back({"eth0", mac, netsim::Ipv4Prefix{ip, 24}});
    return device;
}

// Runs a ping of 4 requests from device 1 to B for 10 seconds. Empty if the
// simulation refuses the network or the ping.
std::optional<netsim::Simulation> run_ping(const netsim::NetworkConfig& config) {
    netsim::Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        std::cerr << "network refused: " << created.error().message << "\n";
        return std::nullopt;
    }
    netsim::Simulation& sim = created.value();
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = IpB;
    const netsim::Result<void> scheduled = netsim::schedule_command(sim, 0, ping);
    if (!scheduled) {
        std::cerr << "ping refused: " << scheduled.error().message << "\n";
        return std::nullopt;
    }
    netsim::advance_until(sim, 10 * netsim::Second, 1'000'000);
    return std::move(sim);
}

// Every frame of a ping from A to B, captured on the cable.
std::vector<PcapRecord> ping_capture() {
    netsim::NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA));
    config.devices.push_back(host(2, "b", MacB, IpB));
    netsim::LinkConfig link;
    link.id = netsim::LinkId{1};
    link.a = {DeviceId{1}, 0};
    link.b = {DeviceId{2}, 0};
    config.links.push_back(link);

    const std::optional<netsim::Simulation> sim = run_ping(config);
    if (!sim) {
        return {};
    }
    return netsim::capture_all_links(netsim::transmissions(*sim));
}

// A ping from A to B with A, B and C (ids 1 to 3) on links 1 to 3 to the
// ports of a switch, as tools/capture/bridge.sh does with a Linux bridge: what
// each host's interface saw. Empty if the simulation refuses it.
std::vector<std::vector<PcapRecord>> bridge_captures() {
    netsim::NetworkConfig config;
    config.devices.push_back(host(1, "a", MacA, IpA));
    config.devices.push_back(host(2, "b", MacB, IpB));
    config.devices.push_back(host(3, "c", MacC, IpC));
    DeviceConfig bridge;
    bridge.id = DeviceId{4};
    bridge.kind = netsim::DeviceKind::Switch;
    bridge.name = "br0";
    constexpr std::uint32_t Ports = 3;
    for (std::uint32_t port = 0; port < Ports; ++port) {
        MacAddress mac = MacA;
        mac.bytes[5] = static_cast<std::uint8_t>(0x11 + port);
        bridge.interfaces.push_back({"port" + std::to_string(port + 1), mac, std::nullopt});
    }
    config.devices.push_back(bridge);
    for (std::uint32_t port = 0; port < Ports; ++port) {
        netsim::LinkConfig link;
        link.id = netsim::LinkId{port + 1};
        link.a = {DeviceId{port + 1}, 0};
        link.b = {DeviceId{4}, port};
        config.links.push_back(link);
    }

    const std::optional<netsim::Simulation> sim = run_ping(config);
    if (!sim) {
        return {};
    }
    // Taken on each host's interface (capture_interface), as tcpdump on the
    // host does: received frames carry their arrival time.
    const std::span<const netsim::Transmission> record = netsim::transmissions(*sim);
    std::vector<std::vector<PcapRecord>> captures;
    captures.reserve(Ports);
    for (std::uint32_t port = 0; port < Ports; ++port) {
        captures.push_back(netsim::capture_interface(record, config, DeviceId{port + 1}, 0));
    }
    return captures;
}

// PC-A 192.0.2.1/24 (1) - R1 (2) - PC-B 198.51.100.1/24 (3), as in
// tests/core/forwarding_test.cpp: A sends four packets that each bring back
// an ICMP error, as captured on A's interface. Empty if the simulation
// refuses something.
//
//     ping B with TTL 1              time exceeded, from R1
//     ping 203.0.113.9 (no route)    network unreachable, from R1
//     ping 198.51.100.77 (nobody)    host unreachable, from R1, 3 s later
//     protocol 253 to B              protocol unreachable, from B
std::vector<PcapRecord> icmp_errors_capture() {
    constexpr MacAddress MacR1Eth0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF0}};
    constexpr MacAddress MacR1Eth1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF1}};
    constexpr Ipv4Address IpR1Eth0 = netsim::make_ipv4_address(192, 0, 2, 254);
    constexpr Ipv4Address IpR1Eth1 = netsim::make_ipv4_address(198, 51, 100, 254);
    constexpr Ipv4Address IpFar = netsim::make_ipv4_address(198, 51, 100, 1);

    netsim::NetworkConfig config;
    DeviceConfig a = host(1, "a", MacA, IpA);
    a.default_gateway = IpR1Eth0;
    DeviceConfig b = host(3, "b", MacB, IpFar);
    b.default_gateway = IpR1Eth1;
    DeviceConfig r1;
    r1.id = DeviceId{2};
    r1.kind = netsim::DeviceKind::Router;
    r1.name = "r1";
    r1.interfaces.push_back({"eth0", MacR1Eth0, netsim::Ipv4Prefix{IpR1Eth0, 24}});
    r1.interfaces.push_back({"eth1", MacR1Eth1, netsim::Ipv4Prefix{IpR1Eth1, 24}});
    config.devices.push_back(a);
    config.devices.push_back(r1);
    config.devices.push_back(b);
    netsim::LinkConfig link_a;
    link_a.id = netsim::LinkId{1};
    link_a.a = {DeviceId{1}, 0};
    link_a.b = {DeviceId{2}, 0};
    config.links.push_back(link_a);
    netsim::LinkConfig link_b;
    link_b.id = netsim::LinkId{2};
    link_b.a = {DeviceId{2}, 1};
    link_b.b = {DeviceId{3}, 0};
    config.links.push_back(link_b);

    netsim::Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        std::cerr << "network refused: " << created.error().message << "\n";
        return {};
    }
    netsim::Simulation& sim = created.value();
    std::vector<netsim::Command> commands;
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.count = 1;
    ping.destination = IpFar;
    ping.ttl = 1;
    commands.emplace_back(ping);
    ping.ttl = netsim::Ipv4DefaultTtl;
    ping.destination = netsim::make_ipv4_address(203, 0, 113, 9);
    commands.emplace_back(ping);
    ping.destination = netsim::make_ipv4_address(198, 51, 100, 77);
    commands.emplace_back(ping);
    netsim::SendIpv4Packet unknown;
    unknown.device = DeviceId{1};
    unknown.destination = IpFar;
    unknown.protocol = 253; // RFC 3692: for experiments
    unknown.payload = {1, 2, 3, 4};
    commands.emplace_back(unknown);
    // One second apart, so the capture reads in order.
    netsim::SimTime time = 0;
    for (const netsim::Command& command : commands) {
        const netsim::Result<void> scheduled = netsim::schedule_command(sim, time, command);
        if (!scheduled) {
            std::cerr << "command refused: " << scheduled.error().message << "\n";
            return {};
        }
        time += netsim::Second;
    }
    netsim::advance_until(sim, 20 * netsim::Second, 1'000'000);
    return netsim::capture_interface(netsim::transmissions(sim), config, DeviceId{1}, 0);
}

// Flips every bit of the checksum at `offset` in the first IPv4 frame.
std::vector<PcapRecord> break_first_ipv4(std::vector<PcapRecord> records, std::size_t offset) {
    for (PcapRecord& record : records) {
        const netsim::Result<netsim::EthernetFrame> frame =
            netsim::parse_ethernet_frame(record.data);
        if (frame && frame.value().header.ether_type == netsim::EtherTypeIpv4 &&
            record.data.size() > offset + 1) {
            record.data[offset] = static_cast<std::uint8_t>(~record.data[offset]);
            record.data[offset + 1] = static_cast<std::uint8_t>(~record.data[offset + 1]);
            break;
        }
    }
    return records;
}

bool write_file(const std::string& path, std::span<const PcapRecord> records) {
    const std::vector<std::uint8_t> bytes = netsim::write_pcap(records);
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ofstream writes chars
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file) {
        std::cerr << "could not write " << path << "\n";
        return false;
    }
    std::cout << "wrote " << path << ": " << records.size() << " frames\n";
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: write_test_captures <folder>\n";
        return 2;
    }
    const std::span<char*> args{argv, static_cast<std::size_t>(argc)};
    const std::string folder = args[1];

    const std::vector<PcapRecord> ping = ping_capture();
    const std::vector<std::vector<PcapRecord>> bridge = bridge_captures();
    const std::vector<PcapRecord> icmp_errors = icmp_errors_capture();
    if (ping.empty() || bridge.size() != 3 || icmp_errors.empty()) {
        return 1;
    }
    bool written = write_file(folder + "/ping.pcap", ping);
    written = write_file(folder + "/ping-bad-ip-checksum.pcap",
                         break_first_ipv4(ping, IpChecksumOffset)) &&
              written;
    written = write_file(folder + "/ping-bad-icmp-checksum.pcap",
                         break_first_ipv4(ping, IcmpChecksumOffset)) &&
              written;
    written = write_file(folder + "/bridge-a.pcap", bridge[0]) && written;
    written = write_file(folder + "/bridge-b.pcap", bridge[1]) && written;
    written = write_file(folder + "/bridge-c.pcap", bridge[2]) && written;
    written = write_file(folder + "/icmp-errors.pcap", icmp_errors) && written;
    return written ? 0 : 1;
}
