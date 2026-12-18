#pragma once

// Ping: echo requests sent once a second, and what came back (RFC 792, "Echo
// or Echo Reply Message"; Kurose and Ross, 8th ed., 5.6).
//
//     StartPing ping;
//     ping.device = DeviceId{1};
//     ping.destination = make_ipv4_address(192, 0, 2, 2);
//     Result<void> scheduled = schedule_command(sim, 0, ping);  // simulation.hpp
//
//     advance_until(sim, 20 * Second, 1'000'000);
//     for (const PingRun& run : ping_runs(sim, DeviceId{1}).value()) {
//         for (const PingProbe& probe : run.probes) { ... }
//     }
//
// It behaves like Linux's ping(8) (ADR-0012):
//
//     t = 0 s   request, sequence 1     each request waits up to 10 seconds
//     t = 1 s   request, sequence 2     for its reply; a reply is matched to
//     t = 2 s   request, sequence 3     its request by identifier and sequence
//     t = 3 s   request, sequence 4
//
// The identifier is a counter per device, so two pings from the same host at
// the same time never take each other's replies. The data is 16 bytes of
// timestamp (when the request was sent, in simulated time) followed by bytes
// counting up from 0x10, as Linux sends it (ping_data).
//
// Every host answers echo requests addressed to one of its own addresses; it
// ignores those sent to a broadcast address, as Linux does by default
// (net.ipv4.icmp_echo_ignore_broadcasts = 1).
//
// An ICMP error belongs to a run when the packet it quotes is one of its echo
// requests: the quoted destination is the run's, the quoted identifier is its
// identifier, and the quoted sequence number names the probe. An error for a
// probe that has its outcome already (a reply, a timeout, another error) is ignored.
//
// What ping can prove: a reply means the path works both ways at that moment.
// What it cannot: no reply does not tell which way failed, or whether the
// other host is only refusing to answer.

#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace netsim {

// Linux's defaults (ADR-0012).
inline constexpr std::uint32_t PingDefaultCount = 4;
inline constexpr std::size_t PingDefaultDataSize = 56;
inline constexpr SimTime PingInterval = 1 * Second;
inline constexpr SimTime PingTimeout = 10 * Second; // per request

// The most data that fits in one Ethernet frame without fragments:
// 1500 - 20 (IPv4 header) - 8 (ICMP header).
inline constexpr std::size_t PingMaxDataSize = 1472;
// The sequence number is 16 bits, and it starts at 1.
inline constexpr std::uint32_t PingMaxCount = 65535;
// Seconds and microseconds, each a little-endian 64-bit number (a struct
// timeval on 64-bit Linux). Data shorter than this carries no timestamp.
inline constexpr std::size_t PingTimestampSize = 16;

// Starts a ping on a host. Refused when scheduled if the count, TTL or data
// size is out of range, or if the destination is a broadcast address (Linux
// asks for ping -b for that).
struct StartPing {
    DeviceId device;
    Ipv4Address destination;
    std::uint32_t count = PingDefaultCount; // 1 to 65535
    std::uint8_t ttl = Ipv4DefaultTtl;      // of the requests; 1 to 255
    std::size_t data_size = PingDefaultDataSize;
};

enum class PingOutcome : std::uint8_t {
    Waiting,                // sent, and less than 10 seconds ago
    Reply,                  // an echo reply came back
    NoReply,                // nothing came back within 10 seconds
    HostUnreachable,        // ARP got no answer for the next hop
    NetworkUnreachable,     // no route: the ping stops, as Linux's does
    TimeExceeded,           // an ICMP time exceeded came back (error_source says from whom)
    DestinationUnreachable, // an ICMP destination unreachable came back (error_code, error_source)
};

// One echo request and what became of it.
struct PingProbe {
    std::uint16_t sequence = 0;
    SimTime sent_time = 0; // when ping sent it; ARP can keep it off the cable a while
    PingOutcome outcome = PingOutcome::Waiting;
    // When the outcome became known: for a reply, when it arrived.
    std::optional<SimTime> outcome_time;
    std::uint8_t reply_ttl = 0; // the TTL of the reply, as received
    // For TimeExceeded and DestinationUnreachable: who sent the error, and its code
    // (icmp.hpp). Once an error is recorded, nothing changes the probe: Linux counts
    // it as an error even if a reply comes later.
    std::optional<Ipv4Address> error_source;
    std::uint8_t error_code = 0;

    friend constexpr bool operator==(const PingProbe&, const PingProbe&) = default;
};

// One ping command on a host, and every request it sent so far.
struct PingRun {
    DeviceId device;
    Ipv4Address destination;
    std::uint16_t identifier = 0;
    std::uint32_t count = 0;
    std::uint8_t ttl = 0;
    std::size_t data_size = 0;
    SimTime start_time = 0;
    std::vector<PingProbe> probes; // in order of sequence number, from 1
    bool stopped = false;          // ended early: the network is unreachable

    friend bool operator==(const PingRun&, const PingRun&) = default;
};

// Reply time minus sent time, for a probe that got a reply; empty otherwise.
[[nodiscard]] std::optional<SimTime> round_trip_time(const PingProbe& probe);

// Whether the run will change no more: every request it will send was sent,
// and none is waiting.
[[nodiscard]] bool finished(const PingRun& run);

// The data of an echo request sent at `time`, as Linux's ping fills it: byte i
// is i (modulo 256), and the first 16 bytes, when there are that many, are the
// timestamp instead.
[[nodiscard]] std::vector<std::uint8_t> ping_data(std::size_t size, SimTime time);

} // namespace netsim
