#include "run.hpp"

#include <netsim/design/document.hpp>
#include <netsim/dissect.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "arguments.hpp"

namespace netsim::cli {

namespace {

// tshark's number column is five characters wide, numbers on the right.
constexpr std::size_t NumberWidth = 5;

std::string pad_left(std::string text, std::size_t width) {
    if (text.size() < width) {
        text.insert(0, width - text.size(), ' ');
    }
    return text;
}

// "    3 0.000001760 192.168.1.10 -> 192.168.1.20 ICMP 98 Echo (ping) request ..."
std::string frame_line(std::size_t number, const PcapRecord& record) {
    const FrameSummary summary = dissect_frame(record.data).summary;
    std::string line = pad_left(std::to_string(number), NumberWidth);
    line += ' ';
    line += format_seconds(record.time);
    line += ' ';
    line += summary.source;
    line += " -> ";
    line += summary.destination;
    line += ' ';
    line += summary.protocol;
    line += ' ';
    line += std::to_string(record.data.size());
    line += ' ';
    line += summary.info;
    line += '\n';
    return line;
}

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

// The address a host sends from to reach `destination`: that of the interface
// on its subnet, or else that of the interface on its gateway's subnet.
std::optional<Ipv4Address> source_address(const DeviceConfig& device, Ipv4Address destination) {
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

// The ping the run started on `device`, if there is one.
const PingRun* first_ping(const Simulation& sim, const std::optional<DeviceId>& device) {
    if (!device.has_value()) {
        return nullptr;
    }
    const std::optional<std::span<const PingRun>> runs = ping_runs(sim, *device);
    if (!runs.has_value() || runs->empty()) {
        return nullptr;
    }
    return &runs->front();
}

RunReport bad_input(std::string errors) {
    RunReport report;
    report.errors = std::move(errors);
    report.exit_code = ExitBadInput;
    return report;
}

// The one device with this name. A name used twice is refused: picking one of
// them would quietly ping from the wrong host.
Result<const DeviceConfig*> find_device_by_name(const NetworkConfig& network,
                                                const std::string& name) {
    const DeviceConfig* found = nullptr;
    std::size_t matches = 0;
    for (const DeviceConfig& device : network.devices) {
        if (device.name == name) {
            found = &device;
            ++matches;
        }
    }
    if (matches == 0) {
        const std::string message = "no device is named \"" + name + "\"";
        return Error{message};
    }
    if (matches > 1) {
        const std::string message = std::to_string(matches) + " devices are named \"" + name +
                                    "\"; rename them so that --ping can tell them apart";
        return Error{message};
    }
    return found;
}

} // namespace

std::string ping_report(const PingRun& run, const std::optional<Ipv4Address>& source_address) {
    const std::string destination = to_string(run.destination);
    std::string text;
    text += "PING " + destination + " (" + destination + ") " + std::to_string(run.data_size) +
            "(" + std::to_string(run.data_size + 28) + ") bytes of data.\n";

    std::vector<std::uint64_t> times_us;
    std::uint64_t errors = 0;
    SimTime end = run.start_time;
    for (const PingProbe& probe : run.probes) {
        end = std::max(end, probe.outcome_time.value_or(probe.sent_time));
        const std::string sequence = std::to_string(probe.sequence);
        switch (probe.outcome) {
            case PingOutcome::Reply: {
                // iputils measures in microseconds, cutting the rest.
                const std::uint64_t us = round_trip_time(probe).value_or(0) / Microsecond;
                times_us.push_back(us);
                text += std::to_string(run.data_size + 8);
                text += " bytes from " + destination;
                text += ": icmp_seq=" + sequence;
                text += " ttl=" + std::to_string(probe.reply_ttl);
                text += " time=" + reply_time(us) + "\n";
                break;
            }
            case PingOutcome::HostUnreachable:
                errors += 1;
                text += "From ";
                text += source_address.has_value() ? to_string(*source_address) : destination;
                text += " icmp_seq=" + sequence + " Destination Host Unreachable\n";
                break;
            case PingOutcome::NetworkUnreachable:
                errors += 1;
                text += "ping: sendmsg: Network is unreachable\n";
                break;
            case PingOutcome::Waiting:
            case PingOutcome::NoReply:
                // Linux prints nothing for a request without a reply.
                break;
        }
    }

    const std::uint64_t sent = run.probes.size();
    const std::uint64_t received = times_us.size();
    // Rounded to milliseconds, as iputils does.
    const std::uint64_t elapsed_ms = ((end - run.start_time) + (Millisecond / 2)) / Millisecond;
    text += "\n--- " + destination + " ping statistics ---\n";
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

RunReport run_design(const design::Document& doc, const RunOptions& options) {
    const std::vector<Problem> problems = validate(doc.network);
    std::string warnings;
    std::string errors;
    for (const Problem& problem : problems) {
        if (problem.severity == Severity::Error) {
            errors += "error: " + problem.message + "\n";
        } else {
            warnings += "warning: " + problem.message + "\n";
        }
    }
    if (has_errors(problems)) {
        return bad_input(warnings + errors + "the network has errors; fix them in the editor\n");
    }

    Result<Simulation> created = create_simulation(doc.network);
    if (!created) {
        return bad_input(warnings + "error: " + created.error().message + "\n");
    }
    Simulation& sim = created.value();

    std::optional<DeviceId> pinger;
    std::optional<Ipv4Address> from_address;
    if (options.ping.has_value()) {
        const Result<const DeviceConfig*> device =
            find_device_by_name(doc.network, options.ping->from);
        if (!device) {
            return bad_input(warnings + "error: --ping: " + device.error().message + "\n");
        }
        StartPing ping;
        ping.device = device.value()->id;
        ping.destination = options.ping->destination;
        ping.count = options.count;
        const Result<void> scheduled = schedule_command(sim, 0, ping);
        if (!scheduled) {
            return bad_input(warnings + "error: --ping: " + scheduled.error().message + "\n");
        }
        pinger = ping.device;
        from_address = source_address(*device.value(), ping.destination);
    }

    // One event at a time, so the run stops the moment the ping is done: the
    // ARP cache would otherwise keep timers going for a while.
    const auto ping_done = [&sim, &pinger]() {
        const PingRun* run = first_ping(sim, pinger);
        return run != nullptr && finished(*run);
    };
    std::uint64_t events = 0;
    bool out_of_budget = false;
    while (!ping_done()) {
        if (events == EventBudget) {
            out_of_budget = true;
            break;
        }
        if (!step(sim)) {
            break;
        }
        ++events;
    }

    RunReport report;
    report.errors = warnings;
    const std::vector<PcapRecord> records = capture_all_links(transmissions(sim));
    for (std::size_t i = 0; i < records.size(); ++i) {
        report.output += frame_line(i + 1, records[i]);
    }
    report.pcap = write_pcap(records);

    if (out_of_budget) {
        report.errors += "error: stopped after " + std::to_string(EventBudget) + " events, at " +
                         format_seconds(current_time(sim)) + " s, before the run was over\n";
        report.exit_code = ExitNoReply;
    }
    const PingRun* run = first_ping(sim, pinger);
    if (run == nullptr) {
        return report;
    }
    if (!report.output.empty()) {
        report.output += '\n';
    }
    report.output += ping_report(*run, from_address);
    const bool all_replied = run->probes.size() == run->count &&
                             std::ranges::all_of(run->probes, [](const PingProbe& p) {
                                 return p.outcome == PingOutcome::Reply;
                             });
    if (!all_replied) {
        report.exit_code = ExitNoReply;
    }
    return report;
}

} // namespace netsim::cli
