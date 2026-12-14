// Writes the pcap files that the tshark tests read (tests/CMakeLists.txt):
//
//     write_test_captures <folder>
//
//     ping.pcap                  two hosts, one cable, a ping of 4 requests
//     ping-bad-ip-checksum.pcap   the same, with the first IPv4 header checksum broken
//     ping-bad-icmp-checksum.pcap the same, with the first ICMP checksum broken
//
// The broken files prove that the tshark check notices a bad checksum: their
// tests expect exactly one problem frame.
//
// The core produces bytes and never touches files (ADR-0010); writing them is
// this program's job. Exit status 0 when every file was written.

#include <netsim/ethernet.hpp>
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

    netsim::Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        std::cerr << "network refused: " << created.error().message << "\n";
        return {};
    }
    netsim::Simulation& sim = created.value();
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = IpB;
    const netsim::Result<void> scheduled = netsim::schedule_command(sim, 0, ping);
    if (!scheduled) {
        std::cerr << "ping refused: " << scheduled.error().message << "\n";
        return {};
    }
    netsim::advance_until(sim, 10 * netsim::Second, 1'000'000);
    return netsim::capture_all_links(netsim::transmissions(sim));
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
    if (ping.empty()) {
        return 1;
    }
    bool written = write_file(folder + "/ping.pcap", ping);
    written = write_file(folder + "/ping-bad-ip-checksum.pcap",
                         break_first_ipv4(ping, IpChecksumOffset)) &&
              written;
    written = write_file(folder + "/ping-bad-icmp-checksum.pcap",
                         break_first_ipv4(ping, IcmpChecksumOffset)) &&
              written;
    return written ? 0 : 1;
}
