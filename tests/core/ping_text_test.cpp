#include <netsim/ipv4_address.hpp>
#include <netsim/ping.hpp>
#include <netsim/ping_text.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using netsim::Ipv4Address;
using netsim::PingOutcome;
using netsim::PingProbe;
using netsim::PingRun;

namespace {

constexpr Ipv4Address Pc1Address = netsim::make_ipv4_address(192, 168, 1, 10);
constexpr Ipv4Address Pc2Address = netsim::make_ipv4_address(192, 168, 1, 20);

PingProbe reply(std::uint16_t sequence, netsim::SimTime sent, netsim::SimTime round_trip) {
    PingProbe probe;
    probe.sequence = sequence;
    probe.sent_time = sent;
    probe.outcome = PingOutcome::Reply;
    probe.outcome_time = sent + round_trip;
    probe.reply_ttl = 64;
    return probe;
}

PingProbe no_reply(std::uint16_t sequence, netsim::SimTime sent) {
    PingProbe probe;
    probe.sequence = sequence;
    probe.sent_time = sent;
    probe.outcome = PingOutcome::NoReply;
    probe.outcome_time = sent + netsim::PingTimeout;
    return probe;
}

PingRun ping_run(std::vector<PingProbe> probes) {
    PingRun run;
    run.destination = Pc2Address;
    run.count = static_cast<std::uint32_t>(probes.size());
    run.data_size = netsim::PingDefaultDataSize;
    run.probes = std::move(probes);
    return run;
}

} // namespace

TEST_CASE("ping results follow Linux's ping", "[ping]") {
    using netsim::Microsecond;
    using netsim::Second;

    SECTION("reply times are rounded as iputils rounds them") {
        const PingRun run = ping_run({
            reply(1, 0, 999 * Microsecond),
            reply(2, 1 * Second, 1'234 * Microsecond),
            reply(3, 2 * Second, 12'345 * Microsecond),
            reply(4, 3 * Second, 123'456 * Microsecond),
        });
        const std::string expected =
            "PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.\n"
            "64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.999 ms\n"
            "64 bytes from 192.168.1.20: icmp_seq=2 ttl=64 time=1.23 ms\n"
            "64 bytes from 192.168.1.20: icmp_seq=3 ttl=64 time=12.3 ms\n"
            "64 bytes from 192.168.1.20: icmp_seq=4 ttl=64 time=123 ms\n"
            "\n"
            "--- 192.168.1.20 ping statistics ---\n"
            "4 packets transmitted, 4 received, 0% packet loss, time 3123ms\n"
            "rtt min/avg/max/mdev = 0.999/34.508/123.456/51.558 ms\n";
        CHECK(netsim::ping_report(run, Pc1Address) == expected);
    }
    SECTION("loss is printed like C's %g") {
        const PingRun one_lost = ping_run({
            reply(1, 0, 1'000 * Microsecond),
            reply(2, 1 * Second, 3'000 * Microsecond),
            no_reply(3, 2 * Second),
        });
        const std::string text = netsim::ping_report(one_lost, Pc1Address);
        CHECK(text.find("3 packets transmitted, 2 received, 33.3333% packet loss, time 12000ms\n"
                        "rtt min/avg/max/mdev = 1.000/2.000/3.000/1.000 ms\n") !=
              std::string::npos);

        const PingRun two_lost = ping_run({
            reply(1, 0, 1'000 * Microsecond),
            no_reply(2, 1 * Second),
            no_reply(3, 2 * Second),
        });
        CHECK(netsim::ping_report(two_lost, Pc1Address).find("66.6667% packet loss") !=
              std::string::npos);

        std::vector<PingProbe> probes;
        for (std::uint32_t i = 1; i <= netsim::PingMaxCount; ++i) {
            const netsim::SimTime sent = (i - 1) * Second;
            probes.push_back(i == 1 ? no_reply(1, sent)
                                    : reply(static_cast<std::uint16_t>(i), sent, Microsecond));
        }
        // Only the statistics: the 65535 reply lines would make megabytes of
        // text, too much for the WebAssembly build's fixed 16 MB of memory.
        CHECK(netsim::ping_statistics(ping_run(probes)).find(", 0.0015259% packet loss") !=
              std::string::npos);
    }
    SECTION("no reply at all prints no rtt line") {
        const std::string text = netsim::ping_report(ping_run({no_reply(1, 0)}), Pc1Address);
        CHECK(
            text.ends_with("1 packets transmitted, 0 received, 100% packet loss, time 10000ms\n"));
    }
}
