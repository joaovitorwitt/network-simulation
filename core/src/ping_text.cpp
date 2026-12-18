#include <netsim/icmp.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/ping_text.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace netsim {

namespace {

// A whole number of thousandths as "12.345", with exactly `decimals` digits
// (1 to 3) after the point; the thousandths beyond them are dropped.
std::string thousandths(std::uint64_t value, std::uint32_t decimals) {
    std::string fraction = std::to_string(value % 1000);
    fraction.insert(0, 3 - fraction.size(), '0');
    fraction.resize(decimals);
    return std::to_string(value / 1000) + "." + fraction;
}

// A round-trip time in microseconds, as iputils prints it: three decimals below
// 1 ms, two below 10 ms, one below 100 ms, none above; rounded, except below
// 1 ms, where every digit is shown.
std::string reply_time(std::uint64_t us) {
    if (us >= 100'000 - 50) {
        return std::to_string((us + 500) / 1000) + " ms";
    }
    if (us >= 10'000 - 5) {
        return thousandths(us + 50, 1) + " ms";
    }
    if (us >= 1000) {
        return thousandths(us + 5, 2) + " ms";
    }
    return thousandths(us, 3) + " ms";
}

std::uint64_t power_of_ten(std::uint32_t exponent) {
    std::uint64_t value = 1;
    for (std::uint32_t i = 0; i < exponent; ++i) {
        value *= 10;
    }
    return value;
}

// lost * 100 / sent, printed as C's "%g" prints it: six significant digits,
// rounded, without trailing zeros ("0", "25", "33.3333", "0.0015259").
std::string loss_percent(std::uint64_t lost, std::uint64_t sent) {
    if (lost == 0 || sent == 0) {
        return "0";
    }
    const std::uint64_t numerator = lost * 100;
    // With 8 decimals, the value has `digits` digits in all; six significant
    // digits then need 14 - digits decimals. sent <= 65535, lost <= sent, so
    // numerator * 10^decimals stays below 2^63.
    const std::uint64_t digits = std::to_string((numerator * power_of_ten(8)) / sent).size();
    auto decimals = static_cast<std::uint32_t>(14 - digits);
    std::uint64_t rounded = ((2 * numerator * power_of_ten(decimals)) + sent) / (2 * sent);
    if (rounded >= 1'000'000 && decimals > 0) { // 99.99995 rounds up to 100
        decimals -= 1;
        rounded = ((2 * numerator * power_of_ten(decimals)) + sent) / (2 * sent);
    }
    std::string text = std::to_string(rounded);
    if (decimals > 0) {
        if (text.size() <= decimals) {
            text.insert(0, decimals + 1 - text.size(), '0');
        }
        text.insert(text.size() - decimals, ".");
        while (text.back() == '0') {
            text.pop_back();
        }
        if (text.back() == '.') {
            text.pop_back();
        }
    }
    return text;
}

// The largest r with r * r <= value.
std::uint64_t integer_sqrt(std::uint64_t value) {
    std::uint64_t low = 0;
    std::uint64_t high = std::min<std::uint64_t>(value, 4'294'967'295);
    while (low < high) {
        const std::uint64_t middle = low + ((high - low + 1) / 2);
        if (middle * middle <= value) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }
    return low;
}

// "rtt min/avg/max/mdev = 0.002/0.002/0.004/0.000 ms", in microseconds like
// iputils: mdev is the standard deviation, sqrt(mean of squares - mean^2).
std::string rtt_line(std::span<const std::uint64_t> times_us) {
    std::uint64_t min = times_us.front();
    std::uint64_t max = times_us.front();
    std::uint64_t sum = 0;
    std::uint64_t sum_of_squares = 0;
    for (const std::uint64_t t : times_us) {
        min = std::min(min, t);
        max = std::max(max, t);
        sum += t;
        sum_of_squares += t * t;
    }
    const std::uint64_t count = times_us.size();
    const std::uint64_t average = sum / count;
    const std::uint64_t mdev = integer_sqrt((sum_of_squares / count) - (average * average));
    return "rtt min/avg/max/mdev = " + thousandths(min, 3) + "/" + thousandths(average, 3) + "/" +
           thousandths(max, 3) + "/" + thousandths(mdev, 3) + " ms\n";
}

// iputils measures in microseconds, cutting the rest.
std::uint64_t reply_microseconds(const PingProbe& probe) {
    return round_trip_time(probe).value_or(0) / Microsecond;
}

// What iputils' pr_icmph() prints for a destination unreachable code.
std::string unreachable_text(std::uint8_t code) {
    switch (code) {
        case IcmpCodeNetworkUnreachable:
            return "Destination Net Unreachable";
        case IcmpCodeHostUnreachable:
            return "Destination Host Unreachable";
        case IcmpCodeProtocolUnreachable:
            return "Destination Protocol Unreachable";
        case IcmpCodePortUnreachable:
            return "Destination Port Unreachable";
        default:
            return "Dest Unreachable, Bad Code: " + std::to_string(code);
    }
}

// "From 192.0.2.254 icmp_seq=1 Time to live exceeded\n": a line about an error,
// whether it came in a message or the host made it up itself (ARP failed).
std::string error_line(const std::string& from, std::uint16_t sequence, const std::string& what) {
    return "From " + from + " icmp_seq=" + std::to_string(sequence) + " " + what + "\n";
}

// Who sent the error a probe got, as text; the destination if somehow unknown.
std::string error_from(const PingProbe& probe, const std::string& fallback) {
    return probe.error_source.has_value() ? to_string(*probe.error_source) : fallback;
}

} // namespace

std::optional<Ipv4Address> ping_source_address(const DeviceConfig& device,
                                               Ipv4Address destination) {
    for (const InterfaceConfig& interface : device.interfaces) {
        if (interface.ipv4.has_value() && contains(*interface.ipv4, destination)) {
            return interface.ipv4->address;
        }
    }
    if (device.default_gateway.has_value()) {
        for (const InterfaceConfig& interface : device.interfaces) {
            if (interface.ipv4.has_value() && contains(*interface.ipv4, *device.default_gateway)) {
                return interface.ipv4->address;
            }
        }
    }
    return std::nullopt;
}

std::string ping_lines(const PingRun& run, const std::optional<Ipv4Address>& source_address) {
    const std::string destination = to_string(run.destination);
    std::string text;
    text += "PING " + destination + " (" + destination + ") " + std::to_string(run.data_size) +
            "(" + std::to_string(run.data_size + 28) + ") bytes of data.\n";

    for (const PingProbe& probe : run.probes) {
        switch (probe.outcome) {
            case PingOutcome::Reply:
                text += std::to_string(run.data_size + 8);
                text += " bytes from " + destination;
                text += ": icmp_seq=" + std::to_string(probe.sequence);
                text += " ttl=" + std::to_string(probe.reply_ttl);
                text += " time=" + reply_time(reply_microseconds(probe)) + "\n";
                break;
            case PingOutcome::HostUnreachable:
                text += error_line(source_address.has_value() ? to_string(*source_address)
                                                              : destination,
                                   probe.sequence, unreachable_text(IcmpCodeHostUnreachable));
                break;
            case PingOutcome::TimeExceeded:
                text += error_line(error_from(probe, destination), probe.sequence,
                                   "Time to live exceeded");
                break;
            case PingOutcome::DestinationUnreachable:
                text += error_line(error_from(probe, destination), probe.sequence,
                                   unreachable_text(probe.error_code));
                break;
            case PingOutcome::NetworkUnreachable:
                text += "ping: sendmsg: Network is unreachable\n";
                break;
            case PingOutcome::Waiting:
            case PingOutcome::NoReply:
                // Linux prints nothing for a request without a reply.
                break;
        }
    }
    return text;
}

std::string ping_statistics(const PingRun& run) {
    std::vector<std::uint64_t> times_us;
    std::uint64_t errors = 0;
    SimTime end = run.start_time;
    for (const PingProbe& probe : run.probes) {
        end = std::max(end, probe.outcome_time.value_or(probe.sent_time));
        if (probe.outcome == PingOutcome::Reply) {
            times_us.push_back(reply_microseconds(probe));
        } else if (probe.outcome == PingOutcome::HostUnreachable ||
                   probe.outcome == PingOutcome::TimeExceeded ||
                   probe.outcome == PingOutcome::DestinationUnreachable ||
                   probe.outcome == PingOutcome::NetworkUnreachable) {
            errors += 1;
        }
    }

    const std::string destination = to_string(run.destination);
    const std::uint64_t sent = run.probes.size();
    const std::uint64_t received = times_us.size();
    // Rounded to milliseconds, as iputils does.
    const std::uint64_t elapsed_ms = ((end - run.start_time) + (Millisecond / 2)) / Millisecond;
    std::string text = "\n--- " + destination + " ping statistics ---\n";
    text +=
        std::to_string(sent) + " packets transmitted, " + std::to_string(received) + " received";
    if (errors > 0) {
        text += ", +" + std::to_string(errors) + " errors";
    }
    if (sent > 0) {
        text += ", " + loss_percent(sent - received, sent) + "% packet loss, time " +
                std::to_string(elapsed_ms) + "ms";
    }
    text += '\n';
    if (!times_us.empty()) {
        text += rtt_line(times_us);
    }
    return text;
}

std::string ping_report(const PingRun& run, const std::optional<Ipv4Address>& source_address) {
    return ping_lines(run, source_address) + ping_statistics(run);
}

} // namespace netsim
