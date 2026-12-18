#include "queues.hpp"

#include <netsim/network_config.hpp>
#include <netsim/simulation.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "run_session.hpp"

namespace netsim::designer {

namespace {

const DeviceConfig* find_device(const NetworkConfig& config, DeviceId id) {
    const auto found = std::ranges::find(config.devices, id, &DeviceConfig::id);
    return (found != config.devices.end()) ? &*found : nullptr;
}

const LinkConfig* find_link(const NetworkConfig& config, LinkId id) {
    const auto found = std::ranges::find(config.links, id, &LinkConfig::id);
    return (found != config.links.end()) ? &*found : nullptr;
}

// "PC-1 eth0", or "?" when the device is not in the network.
std::string interface_text(const NetworkConfig& config, DeviceId device,
                           std::uint32_t interface_index) {
    const DeviceConfig* found = find_device(config, device);
    if (found == nullptr) {
        return "?";
    }
    std::string text = found->name;
    if (interface_index < found->interfaces.size()) {
        text += ' ';
        text += found->interfaces[interface_index].name;
    }
    return text;
}

// "1 frame", "8 frames".
std::string frames_text(std::uint64_t count) {
    return group_digits(count) + ((count == 1) ? " frame" : " frames");
}

// The first SwitchLoop warning, in a sentence that says what to do, or empty.
std::string loop_advice(std::span<const Problem> problems) {
    const auto is_loop = [](const Problem& problem) {
        return problem.kind == ProblemKind::SwitchLoop;
    };
    const auto first = std::ranges::find_if(problems, is_loop);
    if (first == problems.end()) {
        return {};
    }
    std::string text = first->message + ". Remove one of its cables.";
    const auto loops = static_cast<std::uint64_t>(std::ranges::count_if(problems, is_loop));
    if (loops > 1) {
        const std::uint64_t more = loops - 1;
        text += " See Problems for " + group_digits(more) +
                ((more == 1) ? " more loop." : " more loops.");
    }
    return text;
}

} // namespace

float queue_fill(const QueueView& view) {
    if (view.capacity == 0) {
        return 0.0f;
    }
    const std::uint32_t waiting = std::min(view.waiting, view.capacity);
    // Floating point is fine here: this only sizes a drawing.
    return static_cast<float>(static_cast<double>(waiting) / static_cast<double>(view.capacity));
}

bool queue_full(const QueueView& view) {
    return view.waiting >= view.capacity;
}

std::string queue_fill_text(const QueueView& view) {
    return std::to_string(view.waiting) + "/" + std::to_string(view.capacity);
}

std::vector<QueueView> queues_to_draw(std::span<const QueueView> views) {
    std::vector<QueueView> drawn;
    for (const QueueView& view : views) {
        if (view.waiting > 0) {
            drawn.push_back(view);
        }
    }
    return drawn;
}

std::string queue_direction_text(const NetworkConfig& config, const QueueView& view) {
    const LinkConfig* link = find_link(config, view.link);
    if (link == nullptr) {
        return "?";
    }
    const bool a_to_b = (view.direction == Direction::AToB);
    const LinkEndpoint& from = a_to_b ? link->a : link->b;
    const LinkEndpoint& to = a_to_b ? link->b : link->a;
    return interface_text(config, from.device, from.interface_index) + " -> " +
           interface_text(config, to.device, to.interface_index);
}

std::string queue_summary(const QueueView& view) {
    std::string text;
    if (view.waiting > 0) {
        text = std::to_string(view.waiting) + " of " + std::to_string(view.capacity) + " waiting";
    } else {
        text = view.sending ? "empty, sending" : "empty";
    }
    text += ", ";
    text += group_digits(view.dropped);
    text += " dropped";
    return text;
}

void update_drop_marks(std::vector<DropMark>& marks, std::span<const QueueView> views,
                       RealNanoseconds real_elapsed) {
    if (marks.size() != views.size()) {
        marks.clear();
        marks.reserve(views.size());
        for (const QueueView& view : views) {
            marks.push_back(DropMark{.link = view.link, .direction = view.direction});
        }
    }
    for (std::size_t i = 0; i < views.size(); ++i) {
        DropMark& mark = marks[i];
        if (views[i].dropped > mark.dropped) {
            mark.dropped = views[i].dropped;
            mark.age = 0;
        } else {
            mark.age =
                std::min(mark.age + std::min(real_elapsed, DropMarkDuration), DropMarkDuration);
        }
    }
}

float drop_mark_strength(const DropMark& mark) {
    if (mark.age >= DropMarkDuration) {
        return 0.0f;
    }
    return 1.0f - static_cast<float>(static_cast<double>(mark.age) /
                                     static_cast<double>(DropMarkDuration));
}

std::string drop_reason(const Simulation& simulation, const Transmission& transmission) {
    const std::string by = "dropped by " + interface_text(simulation.config, transmission.sender,
                                                          transmission.interface_index);
    switch (transmission.outcome) {
        case TransmissionOutcome::Delivered:
            return {};
        case TransmissionOutcome::DroppedNotConnected:
            return by + ": no cable";
        case TransmissionOutcome::DroppedQueueFull: {
            const LinkConfig* link = transmission.link.has_value()
                                         ? find_link(simulation.config, *transmission.link)
                                         : nullptr;
            if (link == nullptr) {
                return by + ": queue full";
            }
            if (link->queue_capacity == 0) {
                return by + ": the sender was busy and the queue holds no frame (capacity 0)";
            }
            return by + ": queue full, " + frames_text(link->queue_capacity) + " waiting";
        }
    }
    return {};
}

std::string budget_pause_message(std::span<const Problem> problems) {
    const std::string advice = loop_advice(problems);
    if (advice.empty()) {
        return "Paused: too many events at once (more than " + group_digits(EventBudgetPerFrame) +
               " in one frame). Lower the speed, then press Play.";
    }
    return "Paused: too many events at once. " + advice;
}

std::string record_pause_message(std::uint64_t recorded, std::span<const Problem> problems) {
    std::string text = "Paused: " + frames_text(recorded) + " recorded. ";
    const std::string advice = loop_advice(problems);
    text += advice.empty() ? std::string{"Is there a broadcast storm?"} : advice;
    text += " Press Play to record " + group_digits(RecordLimitStep) + " more.";
    return text;
}

std::string group_digits(std::uint64_t value) {
    const std::string digits = std::to_string(value);
    std::string text;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if ((i > 0) && ((digits.size() - i) % 3 == 0)) {
            text += ',';
        }
        text += digits[i];
    }
    return text;
}

} // namespace netsim::designer
