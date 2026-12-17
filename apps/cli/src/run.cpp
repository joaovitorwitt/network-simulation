#include "run.hpp"

#include <netsim/design/document.hpp>
#include <netsim/dissect.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/ping_text.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

// "a", "a and b", "a, b and c".
std::string name_list(const std::vector<std::string>& names) {
    std::string text;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i > 0) {
            text += i + 1 == names.size() ? " and " : ", ";
        }
        text += names[i];
    }
    return text;
}

// The one device with this name. A name used twice is refused: picking one of
// them would quietly ping from, or capture on, the wrong device. An unknown
// name gets the list of names there are, to spot a typo.
Result<const DeviceConfig*> find_device_by_name(const NetworkConfig& network,
                                                const std::string& name, std::string_view option) {
    const DeviceConfig* found = nullptr;
    std::size_t matches = 0;
    std::vector<std::string> names;
    names.reserve(network.devices.size());
    for (const DeviceConfig& device : network.devices) {
        names.push_back(device.name);
        if (device.name == name) {
            found = &device;
            ++matches;
        }
    }
    if (matches == 0) {
        std::string message = "no device is named \"" + name + "\"";
        message +=
            names.empty() ? "; the design has none" : "; the devices are " + name_list(names);
        return Error{message};
    }
    if (matches > 1) {
        const std::string message = std::to_string(matches) + " devices are named \"" + name +
                                    "\"; rename them so that " + std::string{option} +
                                    " can tell them apart";
        return Error{message};
    }
    return found;
}

// The interface --capture names, as the device and its index.
Result<LinkEndpoint> find_interface(const NetworkConfig& network, const CaptureRequest& capture) {
    const Result<const DeviceConfig*> found =
        find_device_by_name(network, capture.device, "--capture");
    if (!found) {
        return found.error();
    }
    const DeviceConfig& device = *found.value();
    std::vector<std::string> names;
    names.reserve(device.interfaces.size());
    for (std::uint32_t i = 0; i < device.interfaces.size(); ++i) {
        if (device.interfaces[i].name == capture.interface_name) {
            return LinkEndpoint{device.id, i};
        }
        names.push_back(device.interfaces[i].name);
    }
    const std::string message = "\"" + device.name + "\" has no interface \"" +
                                capture.interface_name + "\"; it has " + name_list(names);
    return Error{message};
}

bool has_cable(const NetworkConfig& network, const LinkEndpoint& end) {
    return std::ranges::any_of(
        network.links, [&end](const LinkConfig& link) { return link.a == end || link.b == end; });
}

} // namespace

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

    std::optional<LinkEndpoint> capture_on;
    if (options.capture.has_value()) {
        const Result<LinkEndpoint> end = find_interface(doc.network, *options.capture);
        if (!end) {
            return bad_input(warnings + "error: --capture: " + end.error().message + "\n");
        }
        capture_on = end.value();
        if (!has_cable(doc.network, *capture_on)) {
            warnings += "warning: --capture: " + options.capture->interface_name + " of \"" +
                        options.capture->device + "\" has no cable, so it sees nothing\n";
        }
    }

    std::optional<DeviceId> pinger;
    std::optional<Ipv4Address> from_address;
    if (options.ping.has_value()) {
        const Result<const DeviceConfig*> device =
            find_device_by_name(doc.network, options.ping->from, "--ping");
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
        from_address = ping_source_address(*device.value(), ping.destination);
    }

    // One event at a time, so the run stops the moment the ping is done: the
    // ARP cache would otherwise keep timers going for a while.
    const auto ping_done = [&sim, &pinger] {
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
    // The run is over (or stopped), so frames still in flight never arrive:
    // an interface capture leaves them out, as tcpdump would have.
    std::vector<PcapRecord> records;
    if (capture_on.has_value()) {
        const LinkEndpoint end = capture_on.value_or(LinkEndpoint{});
        records =
            capture_interface(transmissions(sim), doc.network, end.device, end.interface_index);
        const SimTime now = current_time(sim);
        std::erase_if(records, [now](const PcapRecord& record) { return record.time > now; });
    } else {
        records = capture_all_links(transmissions(sim));
    }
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
