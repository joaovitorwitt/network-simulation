#include <netsim/host.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace netsim {

std::optional<SimTime> round_trip_time(const PingProbe& probe) {
    if (probe.outcome != PingOutcome::Reply || !probe.outcome_time.has_value()) {
        return std::nullopt;
    }
    return *probe.outcome_time - probe.sent_time;
}

bool finished(const PingRun& run) {
    if (!run.stopped && run.probes.size() < run.count) {
        return false;
    }
    return std::ranges::none_of(
        run.probes, [](const PingProbe& probe) { return probe.outcome == PingOutcome::Waiting; });
}

std::vector<std::uint8_t> ping_data(std::size_t size, SimTime time) {
    // iputils' ping fills the data with 0x00, 0x01, ... and then writes the
    // time of sending over the start, so the pattern seems to begin at 0x10.
    std::vector<std::uint8_t> data(size);
    for (std::size_t i = 0; i < size; ++i) {
        data[i] = static_cast<std::uint8_t>(i & 0xFFU);
    }
    if (size < PingTimestampSize) {
        return data;
    }
    // A struct timeval: seconds and microseconds since the epoch, here since
    // the simulation started, each a little-endian 64-bit number (x86-64).
    const std::uint64_t seconds = time / Second;
    const std::uint64_t microseconds = (time % Second) / Microsecond;
    for (std::size_t i = 0; i < 8; ++i) {
        const std::size_t shift = 8 * i;
        data[i] = static_cast<std::uint8_t>((seconds >> shift) & 0xFFU);
        data[8 + i] = static_cast<std::uint8_t>((microseconds >> shift) & 0xFFU);
    }
    return data;
}

namespace detail {

namespace {

struct WaitingProbe {
    PingRun* run = nullptr;
    PingProbe* probe = nullptr;
};

// The request that an echo with this identifier and sequence number answers,
// if it is still waiting. Identifiers wrap after 65536 pings, so the newest
// run with the identifier is the one that counts.
WaitingProbe find_waiting(HostState& host, std::uint16_t identifier, std::uint16_t sequence) {
    const auto run =
        std::ranges::find(host.pings.rbegin(), host.pings.rend(), identifier, &PingRun::identifier);
    if (run == host.pings.rend() || sequence == 0 || sequence > run->probes.size()) {
        return {};
    }
    PingProbe& probe = run->probes[sequence - 1U];
    if (probe.outcome != PingOutcome::Waiting) {
        return {}; // answered already (a duplicate), timed out or failed
    }
    return WaitingProbe{&*run, &probe};
}

// Sends the run's next request, and sets the timers for its timeout and for
// the request after it.
void send_request(HostState& host, const DeviceConfig& config, SimTime now, std::size_t run_index,
                  HostActions& actions) {
    PingRun& run = host.pings[run_index];
    const auto sequence = static_cast<std::uint16_t>(run.probes.size() + 1);
    PingProbe probe;
    probe.sequence = sequence;
    probe.sent_time = now;
    // Recorded before it is sent: a failure is reported while it is sent.
    run.probes.push_back(probe);

    const std::vector<std::uint8_t> data = ping_data(run.data_size, now);
    IcmpEcho request;
    request.identifier = run.identifier;
    request.sequence = sequence;
    request.data = data;
    const std::vector<std::uint8_t> message = build_icmp_echo(request);

    OutgoingIpv4 packet;
    packet.destination = run.destination;
    packet.protocol = Ipv4ProtocolIcmp;
    packet.ttl = run.ttl;
    // As Linux's ping sends it: its socket does path MTU discovery.
    packet.dont_fragment = true;
    packet.payload = message;
    // This may call ping_send_failed(), which changes `run` in place: the list
    // of runs itself does not change, so the reference stays valid.
    host_send_ipv4(host, config, now, packet, actions);

    if (run.probes.back().outcome == PingOutcome::Waiting) {
        actions.timers.push_back(
            TimerToSet{now + PingTimeout, PingTimeoutTimer{run_index, sequence}});
    }
    if (!run.stopped && run.probes.size() < run.count) {
        actions.timers.push_back(TimerToSet{now + PingInterval, PingSendTimer{run_index}});
    }
}

} // namespace

void host_start_ping(HostState& host, const DeviceConfig& config, SimTime now,
                     const StartPing& ping, HostActions& actions) {
    PingRun run;
    run.device = config.id;
    run.destination = ping.destination;
    run.identifier = host.next_ping_identifier;
    run.count = ping.count;
    run.ttl = ping.ttl;
    run.data_size = ping.data_size;
    run.start_time = now;
    // Wraps from 65535 to 0, as the 16-bit field does.
    host.next_ping_identifier = static_cast<std::uint16_t>(host.next_ping_identifier + 1U);
    host.pings.push_back(std::move(run));
    send_request(host, config, now, host.pings.size() - 1, actions);
}

void ping_on_send_timer(HostState& host, const DeviceConfig& config, SimTime now,
                        const PingSendTimer& timer, HostActions& actions) {
    const PingRun& run = host.pings[timer.run];
    if (run.stopped || run.probes.size() >= run.count) {
        return;
    }
    send_request(host, config, now, timer.run, actions);
}

void ping_on_timeout(HostState& host, SimTime now, const PingTimeoutTimer& timer) {
    PingProbe& probe = host.pings[timer.run].probes[timer.sequence - 1U];
    if (probe.outcome != PingOutcome::Waiting) {
        return; // the reply came, or the request failed
    }
    probe.outcome = PingOutcome::NoReply;
    probe.outcome_time = now;
}

void ping_echo_reply(HostState& host, SimTime now, const IcmpEcho& reply, std::uint8_t ttl) {
    const WaitingProbe found = find_waiting(host, reply.identifier, reply.sequence);
    if (found.probe == nullptr) {
        return; // no request is waiting for it
    }
    found.probe->outcome = PingOutcome::Reply;
    found.probe->outcome_time = now;
    found.probe->reply_ttl = ttl;
}

void ping_icmp_error(HostState& host, SimTime now, Ipv4Address source, const IcmpError& error) {
    const Result<QuotedPacket> quoted = read_quoted_packet(error.quoted);
    if (!quoted) {
        return;
    }
    const QuotedPacket& packet = quoted.value();
    const std::optional<QuotedEcho>& echo = packet.echo;
    if (!echo || echo->is_reply) {
        return; // not about an echo request: a ping sends requests only
    }
    const WaitingProbe found = find_waiting(host, echo->identifier, echo->sequence);
    // The identifier alone is not enough: another ping, or another program,
    // may have used it. The destination tells them apart.
    if (found.probe == nullptr || found.run->destination != packet.header.header.destination) {
        return;
    }
    found.probe->outcome = error.type == IcmpTypeTimeExceeded ? PingOutcome::TimeExceeded
                                                              : PingOutcome::DestinationUnreachable;
    found.probe->outcome_time = now;
    found.probe->error_source = source;
    found.probe->error_code = error.code;
}

void ping_send_failed(HostState& host, const SendFailure& failure) {
    if (failure.protocol != Ipv4ProtocolIcmp) {
        return;
    }
    const Result<IcmpMessage> message = parse_icmp_message(failure.payload);
    if (!message) {
        return;
    }
    const Result<IcmpEcho> echo = parse_icmp_echo(message.value());
    if (!echo || echo.value().is_reply) {
        return; // only requests belong to pings
    }
    const WaitingProbe found = find_waiting(host, echo.value().identifier, echo.value().sequence);
    if (found.probe == nullptr) {
        return;
    }
    found.probe->outcome_time = failure.time;
    if (failure.reason == SendFailureReason::HostUnreachable) {
        found.probe->outcome = PingOutcome::HostUnreachable;
        return;
    }
    // Linux's ping cannot even start: "connect: Network is unreachable".
    found.probe->outcome = PingOutcome::NetworkUnreachable;
    found.run->stopped = true;
}

} // namespace detail

} // namespace netsim
