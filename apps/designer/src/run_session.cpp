#include "run_session.hpp"

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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

std::string format_seconds(SimTime time) {
    std::string fraction = std::to_string(time % Second);
    fraction.insert(0, 9 - fraction.size(), '0');
    return std::to_string(time / Second) + "." + fraction;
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
