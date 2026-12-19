#pragma once

// What the tests that compare us with real Linux captures share
// (linux_capture_test.cpp, linux_bridge_test.cpp; ADR-0008, ADR-0012):
//
//     Rewriting  every captured frame, parsed and written again with our
//                functions, gives the same bytes (apart from padding)
//     Sequence   the same scenario, simulated, sends the same messages in the
//                same order: describe() gives one line per frame with every
//                field compared
//     Rules      what changes on every run (IP identification, ICMP
//                identifier, timestamps, the checksums over them) is not
//                compared by value: each capture must follow rule_problems()
//
// The captures come from the scripts in tools/capture/ and sit in
// tests/data/captures/.

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace linux_capture {

// The addresses the capture scripts give their hosts: A, B and C.
inline constexpr netsim::MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
inline constexpr netsim::MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
inline constexpr netsim::MacAddress MacC{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x03}};
inline constexpr netsim::Ipv4Address IpA = netsim::make_ipv4_address(192, 0, 2, 1);
inline constexpr netsim::Ipv4Address IpB = netsim::make_ipv4_address(192, 0, 2, 2);
inline constexpr netsim::Ipv4Address IpC = netsim::make_ipv4_address(192, 0, 2, 3);

// A file of tests/data/captures/, read whole; empty if it cannot be read.
std::vector<std::uint8_t> read_data_file(const std::string& name);

// A pcap file of tests/data/captures/.
netsim::Result<netsim::PcapCapture> read_capture(const std::string& name);

// A host with one interface, eth0, in a /24.
netsim::DeviceConfig host(std::uint32_t id, std::string name, netsim::MacAddress mac,
                          netsim::Ipv4Address ip);

// Parses a frame down to ARP, ICMP echo or ICMP error and writes it again with our
// functions.
netsim::Result<std::vector<std::uint8_t>> rewrite(std::span<const std::uint8_t> bytes);

// One line per frame with every field the sequence tests compare: no
// identification, identifier, timestamp or checksum, which differ on every run.
std::string describe(const netsim::PcapRecord& record);

// describe() for each record.
std::vector<std::string> describe_all(std::span<const netsim::PcapRecord> records);

// Known difference (ADR-0012): a few seconds after the ping, Linux checks that
// a neighbor it learned is still there, with an ARP request sent to its MAC
// address (not broadcast), which the neighbor answers. Our ARP entries simply
// expire after 60 seconds. Removes each such request and the reply right after
// it; returns how many pairs it removed.
std::size_t remove_unicast_arp_rechecks(std::vector<netsim::PcapRecord>& records);

// What a ping capture must hold whatever its random values: valid checksums,
// one ICMP identifier, no IP identification repeated by a sender, data in
// ping's pattern with a timestamp that is the sending time, requests one second
// apart, and replies that echo their request's data. Returns the problems
// found, one per line; empty when there is none.
std::string rule_problems(std::span<const netsim::PcapRecord> records);

} // namespace linux_capture
