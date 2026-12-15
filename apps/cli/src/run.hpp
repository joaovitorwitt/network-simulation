#pragma once

// netsim run: a design run from time zero, and its report as text. No files
// here: main.cpp reads the design and writes the pcap, so cli_tests can check
// the report directly.
//
//     RunReport report = run_design(doc, options);
//     std::cout << report.output;
//     std::cerr << report.errors;
//     // write report.pcap to options.pcap_path, if given
//     return report.exit_code;
//
// The output, for a ping from PC-1 to PC-2 (two hosts on one cable):
//
//         1 0.000000000 02:00:00:00:01:00 -> ff:ff:ff:ff:ff:ff ARP 60 Who has ...
//         2 0.000001076 02:00:00:00:02:00 -> 02:00:00:00:01:00 ARP 60 192.168.1.20 is at ...
//         3 0.000002152 192.168.1.10 -> 192.168.1.20 ICMP 98 Echo (ping) request ...
//     ...
//
//     PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.
//     64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.004 ms
//     ...
//
//     --- 192.168.1.20 ping statistics ---
//     4 packets transmitted, 4 received, 0% packet loss, time 3000ms
//     rtt min/avg/max/mdev = 0.002/0.002/0.004/0.001 ms
//
// Frame lines follow the columns of tshark (number, time, source, destination,
// protocol, length, info), with "->" for its arrow. They are the frames of the
// pcap, numbered as Wireshark numbers them. The ping part follows Linux's
// ping(8) from iputils: the same lines, the same rounding (times are cut to
// microseconds, as iputils measures them), the same statistics.
//
// Every number is printed with integer arithmetic, so the text is the same,
// byte for byte, on every platform: the golden test compares it.

#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/ping.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "arguments.hpp"

namespace netsim::cli {

// The most events a run may process. A ping of the largest count takes about
// 20 events per request, far less; running out means something loops.
inline constexpr std::uint64_t EventBudget = 10'000'000;

struct RunReport {
    std::string output; // for stdout
    std::string errors; // for stderr: problems in the design, warnings
    int exit_code = ExitSuccess;
    std::vector<std::uint8_t> pcap; // the whole capture, as a pcap file
};

// Runs the design's network. With a ping, until it finishes (or EventBudget
// runs out); without one, until nothing is left to do. Fails with ExitBadInput
// when the network has errors, or the ping names no device, a device whose name
// is used twice, or something StartPing refuses.
[[nodiscard]] RunReport run_design(const design::Document& doc, const RunOptions& options);

// The ping part of the report, from "PING" to the statistics. Exposed for
// cli_tests, which build runs that a real network can hardly produce.
// source_address is the pinging host's own address, if it has one: Linux
// names it in "From ... Destination Host Unreachable".
[[nodiscard]] std::string ping_report(const PingRun& run,
                                      const std::optional<Ipv4Address>& source_address);

} // namespace netsim::cli
