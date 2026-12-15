#pragma once

// A ping's results as text, the way Linux's ping(8) from iputils prints them
// (ADR-0012). The CLI prints this after a run; the editor shows it, line by
// line, while the run goes on.
//
//     PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.        <- ping_lines
//     64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.004 ms
//     ...
//                                                                    <- ping_statistics
//     --- 192.168.1.20 ping statistics ---
//     4 packets transmitted, 4 received, 0% packet loss, time 3000ms
//     rtt min/avg/max/mdev = 0.002/0.002/0.004/0.001 ms
//
// The same lines, the same rounding (times are cut to microseconds, as iputils
// measures them), the same statistics. Every number is printed with integer
// arithmetic, so the text is the same, byte for byte, on every platform.

#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>

#include <optional>
#include <string>

namespace netsim {

// The address a host sends from to reach `destination`: that of the interface
// on its subnet, or else that of the interface on its gateway's subnet. Empty
// when the host has no route there.
[[nodiscard]] std::optional<Ipv4Address> ping_source_address(const DeviceConfig& device,
                                                             Ipv4Address destination);

// The "PING ..." line, then one line per request that got a reply or an error.
// A request still waiting, or that got nothing back, prints nothing, as on
// Linux. source_address is the pinging host's own address, if it has one: Linux
// names it in "From ... Destination Host Unreachable".
[[nodiscard]] std::string ping_lines(const PingRun& run,
                                     const std::optional<Ipv4Address>& source_address);

// A blank line, then the statistics ping prints when it ends.
[[nodiscard]] std::string ping_statistics(const PingRun& run);

// ping_lines, then ping_statistics: everything ping prints.
[[nodiscard]] std::string ping_report(const PingRun& run,
                                      const std::optional<Ipv4Address>& source_address);

} // namespace netsim
