#include "run_session.hpp"

#include <netsim/design/document.hpp>
#include <netsim/event_queue.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/ping_text.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "canvas_view.hpp"

namespace netsim::designer {

namespace {

// 1, 2 and 5 times each power of ten from 100 to 500'000'000, then MaxSpeed.
constexpr std::size_t FirstDecade = 100;
constexpr std::size_t DecadeCount = 7; // 1e2 .. 1e8
constexpr std::array<SimTime, 3> StepsPerDecade{1, 2, 5};
constexpr std::size_t SpeedStepCount = (DecadeCount * StepsPerDecade.size()) + 1;

constexpr std::array<SimTime, SpeedStepCount> make_speed_steps() {
    std::array<SimTime, SpeedStepCount> steps{};
    SimTime decade = FirstDecade;
    std::size_t next = 0;
    for (std::size_t d = 0; d < DecadeCount; ++d) {
        for (const SimTime multiple : StepsPerDecade) {
            steps.at(next) = multiple * decade;
            ++next;
        }
        decade *= 10;
    }
    steps.at(next) = MaxSpeed;
    return steps;
}

constexpr std::array<SimTime, SpeedStepCount> SpeedSteps = make_speed_steps();
static_assert(SpeedSteps.front() == 100);
static_assert(SpeedSteps.back() == MaxSpeed);
static_assert(SpeedSteps.at(SpeedStepCount - 2) == 500 * Millisecond);

const DeviceConfig* find_device(const NetworkConfig& config, DeviceId id) {
    const auto found = std::ranges::find(config.devices, id, &DeviceConfig::id);
    return (found != config.devices.end()) ? &*found : nullptr;
}

const LinkConfig* find_link(const NetworkConfig& config, LinkId id) {
    const auto found = std::ranges::find(config.links, id, &LinkConfig::id);
    return (found != config.links.end()) ? &*found : nullptr;
}

// A delivered frame that has not arrived yet, or arrives right now, can still
// be drawn; everything else is finished for good, because time only moves
// forward.
bool is_finished(const Transmission& transmission, SimTime now) {
    return (transmission.outcome != TransmissionOutcome::Delivered) ||
           !transmission.arrival_time.has_value() || (*transmission.arrival_time < now);
}

// Moves first_unfinished past the transmissions that have finished. It stops
// at the first one still going: a later one may have finished already (a
// faster cable), and frames_in_flight() skips it.
void skip_finished(RunSession& run) {
    const std::span<const Transmission> record = transmissions(run.simulation);
    const SimTime now = current_time(run.simulation);
    while ((run.first_unfinished < record.size()) &&
           is_finished(record[run.first_unfinished], now)) {
        ++run.first_unfinished;
    }
}

// What run_to_next_frame needs to undo a trial run. The four logs only grow, so
// their old lengths are enough to cut them back; the rest (devices, cables and
// the event queue) is small, so it is copied. Copying the whole simulation would
// copy the logs too, and after a broadcast storm they hold millions of frames.
struct Checkpoint {
    std::vector<detail::DeviceState> devices;
    std::vector<detail::LinkState> links;
    EventQueue<detail::SimEvent> events;
    std::size_t record = 0;
    std::size_t failures = 0;
    std::size_t decisions = 0;
    std::size_t router_decisions = 0;
};

Checkpoint save_checkpoint(const Simulation& simulation) {
    return Checkpoint{
        .devices = simulation.devices,
        .links = simulation.links,
        .events = simulation.events,
        .record = simulation.record.size(),
        .failures = simulation.failures.size(),
        .decisions = simulation.decisions.size(),
        .router_decisions = simulation.router_decisions.size(),
    };
}

void restore_checkpoint(Simulation& simulation, Checkpoint checkpoint) {
    simulation.devices = std::move(checkpoint.devices);
    simulation.links = std::move(checkpoint.links);
    simulation.events = std::move(checkpoint.events);
    const auto cut = [](auto& log, std::size_t size) {
        log.erase(log.begin() + static_cast<std::ptrdiff_t>(size), log.end());
    };
    cut(simulation.record, checkpoint.record);
    cut(simulation.failures, checkpoint.failures);
    cut(simulation.decisions, checkpoint.decisions);
    cut(simulation.router_decisions, checkpoint.router_decisions);
}

} // namespace

std::optional<RunSession> start_run(const design::Document& doc, std::vector<Problem>& problems) {
    problems = validate(doc.network);
    if (has_errors(problems)) {
        return std::nullopt;
    }
    Result<Simulation> simulation = create_simulation(doc.network);
    if (!simulation) {
        // validate() found no error, so this is not expected; report it anyway.
        Problem problem;
        problem.message = simulation.error().message;
        problems.push_back(problem);
        return std::nullopt;
    }
    return RunSession{.simulation = std::move(simulation.value())};
}

Item first_error_item(std::span<const Problem> problems) {
    for (const Problem& problem : problems) {
        if (problem.severity != Severity::Error) {
            continue;
        }
        if (problem.device.has_value()) {
            return device_item(*problem.device);
        }
        if (problem.link.has_value()) {
            return link_item(*problem.link);
        }
    }
    return Item{};
}

UpdateOutcome update_run(RunSession& run, RealNanoseconds real_elapsed) {
    if (run.paused) {
        return UpdateOutcome::Paused;
    }
    // real <= 1e8 and speed <= 1e9, so the product stays far below 2^64.
    const RealNanoseconds real = std::min(real_elapsed, MaxRealStep);
    const std::uint64_t scaled = (real * run.speed) + run.remainder;
    const SimTime advance = scaled / RealSecond;
    run.remainder = scaled % RealSecond;

    const SimTime target = current_time(run.simulation) + advance;
    const AdvanceResult result = advance_until(run.simulation, target, EventBudgetPerFrame);
    skip_finished(run);
    const std::uint64_t recorded = transmissions(run.simulation).size();
    if (recorded >= run.record_limit) {
        run.paused = true;
        run.remainder = 0;
        run.record_limit = recorded + RecordLimitStep;
        return UpdateOutcome::RecordLimit;
    }
    if (result == AdvanceResult::BudgetExceeded) {
        run.paused = true;
        run.remainder = 0;
        return UpdateOutcome::BudgetExceeded;
    }
    return UpdateOutcome::Advanced;
}

bool step_run(RunSession& run) {
    run.paused = true;
    run.remainder = 0;
    const bool stepped = step(run.simulation);
    skip_finished(run);
    return stepped;
}

Result<void> send_test_frame(RunSession& run, DeviceId from, DeviceId to) {
    const NetworkConfig& config = run.simulation.config;
    const DeviceConfig* sender = find_device(config, from);
    const DeviceConfig* target = find_device(config, to);
    if ((sender == nullptr) || (target == nullptr)) {
        return Error{"the device is not in the running network"};
    }
    if (sender->interfaces.empty() || target->interfaces.empty()) {
        return Error{"both devices need a network interface"};
    }
    const std::string text = "Test frame from " + sender->name + " to " + target->name;
    const SendTestFrame command{
        .device = from,
        .interface_index = 0,
        .destination = target->interfaces.front().mac,
        .payload = std::vector<std::uint8_t>(text.begin(), text.end()),
    };
    return schedule_command(run.simulation, current_time(run.simulation), command);
}

NextFrameOutcome run_to_next_frame(RunSession& run) {
    run.paused = true;
    run.remainder = 0;
    const std::size_t sent_before = transmissions(run.simulation).size();
    if (!next_event_time(run.simulation).has_value()) {
        return NextFrameOutcome::NoneComing;
    }
    Checkpoint before = save_checkpoint(run.simulation);
    for (std::uint64_t events = 0;; ++events) {
        if (transmissions(run.simulation).size() > sent_before) {
            skip_finished(run);
            return NextFrameOutcome::Reached;
        }
        if (events == NextFrameEventBudget) {
            restore_checkpoint(run.simulation, std::move(before));
            return NextFrameOutcome::BudgetExceeded;
        }
        if (!step(run.simulation)) {
            restore_checkpoint(run.simulation, std::move(before));
            return NextFrameOutcome::NoneComing;
        }
    }
}

Result<void> start_ping(RunSession& run, DeviceId from, std::string_view destination) {
    if (find_device(run.simulation.config, from) == nullptr) {
        return Error{"the device is not in the running network"};
    }
    const Result<Ipv4Address> address = parse_ipv4_address(destination);
    if (!address) {
        return address.error();
    }
    StartPing ping;
    ping.device = from;
    ping.destination = address.value();
    return schedule_command(run.simulation, current_time(run.simulation), ping);
}

std::string host_address_text(const NetworkConfig& config, DeviceId device) {
    const DeviceConfig* found = find_device(config, device);
    if (found == nullptr) {
        return {};
    }
    for (const InterfaceConfig& interface : found->interfaces) {
        if (interface.ipv4.has_value()) {
            return to_string(interface.ipv4->address);
        }
    }
    return {};
}

std::string ping_terminal(const RunSession& run, DeviceId host) {
    const DeviceConfig* device = find_device(run.simulation.config, host);
    const std::optional<std::span<const PingRun>> runs = ping_runs(run.simulation, host);
    if (device == nullptr || !runs.has_value()) {
        return {};
    }
    std::string text;
    for (const PingRun& ping : *runs) {
        if (!text.empty()) {
            text += '\n';
        }
        text +=
            "$ ping -c " + std::to_string(ping.count) + " " + to_string(ping.destination) + "\n";
        text += ping_lines(ping, ping_source_address(*device, ping.destination));
        if (finished(ping)) {
            text += ping_statistics(ping);
        }
    }
    return text;
}

std::span<const SimTime> speed_steps() {
    return SpeedSteps;
}

std::size_t speed_step_index(SimTime speed) {
    std::size_t index = 0;
    for (std::size_t i = 0; i < SpeedSteps.size(); ++i) {
        if (SpeedSteps.at(i) <= speed) {
            index = i;
        }
    }
    return index;
}

std::optional<float> frame_progress(const Transmission& transmission, SimTime now) {
    if ((transmission.outcome != TransmissionOutcome::Delivered) ||
        !transmission.arrival_time.has_value()) {
        return std::nullopt;
    }
    const SimTime start = transmission.start_time;
    const SimTime arrival = *transmission.arrival_time;
    if ((now < start) || (now > arrival) || (arrival == start)) {
        return std::nullopt;
    }
    // Floating point is fine here: this only places a drawing, it is not part
    // of the simulation's state.
    return static_cast<float>(static_cast<double>(now - start) /
                              static_cast<double>(arrival - start));
}

std::vector<FrameInFlight> frames_in_flight(const RunSession& run) {
    std::vector<FrameInFlight> frames;
    const std::span<const Transmission> record = transmissions(run.simulation);
    const SimTime now = current_time(run.simulation);
    for (std::size_t i = run.first_unfinished; i < record.size(); ++i) {
        const Transmission& transmission = record[i];
        const std::optional<float> progress = frame_progress(transmission, now);
        if (progress.has_value() && transmission.link.has_value()) {
            frames.push_back(FrameInFlight{
                .transmission = i,
                .link = *transmission.link,
                .direction = transmission.direction,
                .progress = *progress,
            });
        }
    }
    return frames;
}

std::string format_speed(SimTime speed) {
    if (speed >= MaxSpeed) {
        return "real time";
    }
    if ((speed >= Millisecond) && (speed % Millisecond == 0)) {
        return std::to_string(speed / Millisecond) + " ms/s";
    }
    if ((speed >= Microsecond) && (speed % Microsecond == 0)) {
        return std::to_string(speed / Microsecond) + " us/s";
    }
    return std::to_string(speed) + " ns/s";
}

const char* outcome_text(const Transmission& transmission, SimTime now) {
    switch (transmission.outcome) {
        case TransmissionOutcome::Delivered:
            if (transmission.arrival_time.has_value() && (*transmission.arrival_time > now)) {
                return "In flight";
            }
            return "Delivered";
        case TransmissionOutcome::DroppedQueueFull:
            return "Dropped: queue full";
        case TransmissionOutcome::DroppedNotConnected:
            return "Dropped: no cable";
    }
    return "?";
}

std::uint64_t frame_number(const Transmission& transmission) {
    return transmission.number + 1;
}

namespace {

// The decision behind a frame a switch sent, or nullptr.
const SwitchDecision* decision_of(const Simulation& simulation, const Transmission& transmission) {
    // A router's frames point to router decisions instead.
    const DeviceConfig* sender = find_device(simulation.config, transmission.sender);
    if ((sender == nullptr) || (sender->kind != DeviceKind::Switch)) {
        return nullptr;
    }
    const std::span<const SwitchDecision> decisions = switch_decisions(simulation);
    if (!transmission.decision.has_value() || (*transmission.decision >= decisions.size())) {
        return nullptr;
    }
    return &decisions[static_cast<std::size_t>(*transmission.decision)];
}

// The decision behind a frame a router forwarded, or nullptr.
const RouterDecision* forwarding_decision_of(const Simulation& simulation,
                                             const Transmission& transmission) {
    const DeviceConfig* sender = find_device(simulation.config, transmission.sender);
    if ((sender == nullptr) || (sender->kind != DeviceKind::Router)) {
        return nullptr;
    }
    const std::span<const RouterDecision> decisions = router_decisions(simulation);
    if (!transmission.decision.has_value() || (*transmission.decision >= decisions.size())) {
        return nullptr;
    }
    return &decisions[static_cast<std::size_t>(*transmission.decision)];
}

std::string port_name(const DeviceConfig* device, std::uint32_t port) {
    if ((device != nullptr) && (port < device->interfaces.size())) {
        return device->interfaces[port].name;
    }
    return "port " + std::to_string(port + 1);
}

// "port2", "port2 and port3", "port2, port3 and port4".
std::string port_list(const DeviceConfig* device, std::span<const std::uint32_t> ports) {
    std::string text;
    for (std::size_t i = 0; i < ports.size(); ++i) {
        if (i > 0) {
            text += (i + 1 == ports.size()) ? " and " : ", ";
        }
        text += port_name(device, ports[i]);
    }
    return text;
}

std::string flood_text(const DeviceConfig* device, const SwitchDecision& decision) {
    if (decision.out_ports.empty()) {
        return "flooded, but no other port has a cable";
    }
    return "flooded out of " + port_list(device, decision.out_ports);
}

} // namespace

FrameKind frame_kind(const Simulation& simulation, const Transmission& transmission) {
    if (forwarding_decision_of(simulation, transmission) != nullptr) {
        return FrameKind::Forwarded;
    }
    const SwitchDecision* decision = decision_of(simulation, transmission);
    if (decision == nullptr) {
        return FrameKind::Sent;
    }
    return (decision->action == SwitchAction::Flooded) ? FrameKind::Flooded : FrameKind::Forwarded;
}

std::string switch_decision_text(const NetworkConfig& config, const SwitchDecision& decision) {
    const DeviceConfig* device = find_device(config, decision.device);
    const std::string name = (device != nullptr) ? device->name : std::string{"The switch"};
    const std::string destination = to_string(decision.destination);
    switch (decision.action) {
        case SwitchAction::Flooded:
            if (is_broadcast(decision.destination)) {
                if (decision.out_ports.empty()) {
                    return name + " floods every broadcast frame, but no other port has a cable";
                }
                return name + " floods every broadcast frame: sent out of " +
                       port_list(device, decision.out_ports);
            }
            if (is_multicast(decision.destination)) {
                return name + " floods every multicast frame (" + destination +
                       "): " + flood_text(device, decision);
            }
            return name + " does not know " + destination + ": " + flood_text(device, decision);
        case SwitchAction::Forwarded: {
            const std::string port = decision.out_ports.empty()
                                         ? std::string{"?"}
                                         : port_name(device, decision.out_ports.front());
            return name + " knows " + destination + " is behind " + port + ": forwarded there only";
        }
        case SwitchAction::Filtered:
            return name + " knows " + destination + " is behind " +
                   port_name(device, decision.in_port) +
                   ", where the frame came from: filtered (dropped)";
        case SwitchAction::DroppedInvalidSource:
            return name + " dropped the frame: its source " + to_string(decision.source) +
                   " is a group address";
        case SwitchAction::DroppedReserved:
            return name + " dropped the frame: " + destination + " is reserved for the link itself";
        case SwitchAction::DroppedMalformed:
            return name + " dropped the frame: it is shorter than an Ethernet header";
    }
    return {};
}

std::string router_decision_text(const NetworkConfig& config, const RouterDecision& decision) {
    const DeviceConfig* device = find_device(config, decision.device);
    const std::string name = (device != nullptr) ? device->name : std::string{"The router"};
    const std::string destination = to_string(decision.destination);
    const std::string source = to_string(decision.source);
    const std::vector<Route> table =
        (device != nullptr) ? routing_table(*device) : std::vector<Route>{};
    // ", sent time exceeded to 192.0.2.1", only when the error left the router:
    // the rules may forbid it, and without a route back it goes nowhere.
    const bool error_left =
        decision.icmp_error_sent && lookup_route(table, decision.source).has_value();
    const auto error = [&](std::string_view what) {
        return error_left ? ", sent " + std::string{what} + " to " + source
                          : std::string{": dropped"};
    };
    switch (decision.action) {
        case RouterAction::Forwarded: {
            if (!decision.route.has_value()) {
                break;
            }
            const Route& route = *decision.route;
            std::string text =
                name + ": " + destination + " matches " + to_string(route.destination);
            std::size_t matches = 0;
            std::size_t as_long = 0;
            for (const Route& other : table) {
                if (contains(other.destination, decision.destination)) {
                    ++matches;
                    as_long += (other.destination.length == route.destination.length) ? 1U : 0U;
                }
            }
            if (matches > 1) {
                // Two routes with the same prefix: the connected one won.
                text += (as_long > 1) ? " (best of " : " (longest of ";
                text += std::to_string(matches) + " matches)";
            }
            text += " -> " + port_name(device, route.interface_index);
            if (route.next_hop.has_value()) {
                text += " via " + to_string(*route.next_hop);
            }
            text += ", TTL " + std::to_string(decision.ttl_before) + " -> " +
                    std::to_string(decision.ttl_after);
            return text;
        }
        case RouterAction::Delivered:
            if ((device != nullptr) &&
                std::ranges::any_of(device->interfaces, [&](const InterfaceConfig& interface) {
                    return interface.ipv4.has_value() &&
                           (interface.ipv4->address == decision.destination);
                })) {
                return name + ": " + destination + " is its own address: delivered to " + name;
            }
            return name + ": " + destination + " is a broadcast address: delivered to " + name +
                   ", not forwarded";
        case RouterAction::DroppedInvalid:
            return name + ": the IPv4 header is invalid: dropped";
        case RouterAction::DroppedBroadcast:
            return name + ": sent to a broadcast or multicast address: not forwarded";
        case RouterAction::TtlExpired:
            return name + ": TTL expired" + error("time exceeded");
        case RouterAction::NoRoute:
            return name + ": no route to " + destination + error("network unreachable");
        case RouterAction::NextHopUnreachable:
            return name + ": " + to_string(decision.next_hop.value_or(decision.destination)) +
                   " did not answer ARP" + error("host unreachable");
    }
    return {};
}

std::vector<std::size_t> arrival_decisions(const Simulation& simulation,
                                           const Transmission& transmission) {
    std::vector<std::size_t> found;
    const std::optional<DeviceId> to = receiver(simulation, transmission);
    if (!to.has_value() || !transmission.arrival_time.has_value()) {
        return found;
    }
    const DeviceConfig* device = find_device(simulation.config, *to);
    if ((device == nullptr) || (device->kind != DeviceKind::Router)) {
        return found;
    }
    // Decisions are recorded as time passes, so the first one is found by its
    // time. A second one, when ARP gives up, comes at most 3 s later.
    constexpr SimTime GiveUpWithin = 4 * Second;
    const SimTime arrival = *transmission.arrival_time;
    const std::span<const RouterDecision> decisions = router_decisions(simulation);
    const auto first = std::ranges::lower_bound(decisions, arrival, {}, &RouterDecision::time);
    for (auto i = static_cast<std::size_t>(first - decisions.begin()); i < decisions.size(); ++i) {
        const RouterDecision& decision = decisions[i];
        if (decision.time > arrival + GiveUpWithin) {
            break;
        }
        if (decision.transmission != transmission.number) {
            continue;
        }
        found.push_back(i);
        // Only a forwarded packet can have a second one.
        if (decision.action != RouterAction::Forwarded) {
            break;
        }
    }
    return found;
}

std::optional<Route> route_of_frame(const Simulation& simulation, DeviceId router,
                                    const Transmission& transmission) {
    const RouterDecision* sent = forwarding_decision_of(simulation, transmission);
    if ((sent != nullptr) && (sent->device == router)) {
        return sent->route;
    }
    const std::vector<std::size_t> arrived = arrival_decisions(simulation, transmission);
    if (arrived.empty()) {
        return std::nullopt;
    }
    const RouterDecision& decision = router_decisions(simulation)[arrived.front()];
    return (decision.device == router) ? decision.route : std::nullopt;
}

std::string frame_reason(const Simulation& simulation, const Transmission& transmission) {
    std::string text;
    if (const SwitchDecision* switched = decision_of(simulation, transmission)) {
        text = switch_decision_text(simulation.config, *switched);
    } else if (const RouterDecision* routed = forwarding_decision_of(simulation, transmission)) {
        text = router_decision_text(simulation.config, *routed);
    }
    const std::span<const RouterDecision> decisions = router_decisions(simulation);
    for (const std::size_t index : arrival_decisions(simulation, transmission)) {
        if (!text.empty()) {
            text += '\n';
        }
        text += router_decision_text(simulation.config, decisions[index]);
    }
    return text;
}

std::optional<DeviceId> receiver(const Simulation& simulation, const Transmission& transmission) {
    if (!transmission.link.has_value()) {
        return std::nullopt;
    }
    const LinkConfig* link = find_link(simulation.config, *transmission.link);
    if (link == nullptr) {
        return std::nullopt;
    }
    return (transmission.direction == Direction::AToB) ? link->b.device : link->a.device;
}

} // namespace netsim::designer
