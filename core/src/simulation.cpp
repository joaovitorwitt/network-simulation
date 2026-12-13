#include <netsim/assert.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/event_queue.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace netsim {

namespace {

using detail::ArrivalEvent;
using detail::Attachment;
using detail::Channel;
using detail::SenderFreeEvent;
using detail::SendFrameEvent;

// Preamble (7), start frame delimiter (1) and frame check sequence (4): sent
// with every frame but not part of the buffer (ADR-0008).
constexpr SimTime FramingBytes = 12;
// Framing plus the interframe gap (12): how long the sender is busy, beyond
// the buffer itself.
constexpr SimTime FramingAndGapBytes = 24;

// Nanoseconds to send one byte: 8 bits at `speed` megabits per second, that is
// 8000 / speed ns. Exact for 10, 100 and 1000 Mb/s (800, 80 and 8 ns).
SimTime byte_time(LinkSpeed speed) {
    return 8000 / static_cast<SimTime>(speed);
}

std::optional<std::size_t> find_device(const NetworkConfig& config, DeviceId id) {
    for (std::size_t i = 0; i < config.devices.size(); ++i) {
        if (config.devices[i].id == id) {
            return i;
        }
    }
    return std::nullopt;
}

Channel& channel_of(Simulation& simulation, std::size_t link, Direction direction) {
    detail::LinkState& state = simulation.links[link];
    return direction == Direction::AToB ? state.a_to_b : state.b_to_a;
}

void record_drop(Simulation& simulation, const SendFrameEvent& send,
                 std::optional<Attachment> attachment, TransmissionOutcome outcome) {
    Transmission t;
    t.number = simulation.record.size();
    t.sender = simulation.config.devices[send.device].id;
    t.interface_index = send.interface_index;
    if (attachment) {
        t.link = simulation.config.links[attachment->link].id;
        t.direction = attachment->direction;
    }
    t.start_time = current_time(simulation.events);
    t.frame = send.frame;
    t.outcome = outcome;
    simulation.record.push_back(std::move(t));
}

// Puts a frame on the cable now. The sender must be free.
void start_transmission(Simulation& simulation, std::size_t link, Direction direction,
                        std::vector<std::uint8_t> frame) {
    const LinkConfig& config = simulation.config.links[link];
    Channel& channel = channel_of(simulation, link, direction);
    NETSIM_CORE_ASSERT(!channel.busy, "a frame was started while the sender was busy");

    const SimTime now = current_time(simulation.events);
    const SimTime bytes = frame.size();
    const SimTime per_byte = byte_time(config.speed);
    const SimTime arrival = now + ((bytes + FramingBytes) * per_byte) + config.propagation_delay;
    const SimTime free_again = now + ((bytes + FramingAndGapBytes) * per_byte);

    const LinkEndpoint& sender = direction == Direction::AToB ? config.a : config.b;
    Transmission t;
    t.number = simulation.record.size();
    t.sender = sender.device;
    t.interface_index = sender.interface_index;
    t.link = config.id;
    t.direction = direction;
    t.start_time = now;
    t.arrival_time = arrival;
    t.frame = std::move(frame);
    t.outcome = TransmissionOutcome::Delivered;
    simulation.record.push_back(std::move(t));

    channel.busy = true;
    const ArrivalEvent arrives{simulation.record.size() - 1, link, direction};
    schedule(simulation.events, arrival, detail::SimEvent{arrives});
    schedule(simulation.events, free_again, detail::SimEvent{SenderFreeEvent{link, direction}});
}

void handle(Simulation& simulation, SendFrameEvent& send) {
    const std::optional<Attachment> attachment =
        simulation.devices[send.device].attachments[send.interface_index];
    if (!attachment) {
        record_drop(simulation, send, std::nullopt, TransmissionOutcome::DroppedNotConnected);
        return;
    }
    Channel& channel = channel_of(simulation, attachment->link, attachment->direction);
    if (!channel.busy) {
        start_transmission(simulation, attachment->link, attachment->direction,
                           std::move(send.frame));
        return;
    }
    // The capacity counts frames waiting, not the one being sent.
    const std::uint32_t capacity = simulation.config.links[attachment->link].queue_capacity;
    if (channel.waiting.size() < capacity) {
        channel.waiting.push_back(std::move(send.frame));
        return;
    }
    record_drop(simulation, send, attachment, TransmissionOutcome::DroppedQueueFull);
}

void handle(Simulation& simulation, const SenderFreeEvent& sender_free) {
    Channel& channel = channel_of(simulation, sender_free.link, sender_free.direction);
    channel.busy = false;
    if (channel.waiting.empty()) {
        return;
    }
    std::vector<std::uint8_t> next = std::move(channel.waiting.front());
    channel.waiting.pop_front();
    start_transmission(simulation, sender_free.link, sender_free.direction, std::move(next));
}

// The whole frame has reached the far end of the link. The receiving card
// reads the destination address and keeps the frame or ignores it, as a real
// card does in hardware (Kurose and Ross, 8th ed., 6.4.1).
void handle(Simulation& simulation, const ArrivalEvent& arrival) {
    const LinkConfig& link = simulation.config.links[arrival.link];
    const detail::LinkState& state = simulation.links[arrival.link];
    const bool to_b = arrival.direction == Direction::AToB;
    const LinkEndpoint& receiver = to_b ? link.b : link.a;
    const std::size_t device = to_b ? state.device_b : state.device_a;
    const MacAddress own =
        simulation.config.devices[device].interfaces[receiver.interface_index].mac;

    const Transmission& t = simulation.record[arrival.transmission];
    const Result<EthernetFrame> frame = parse_ethernet_frame(t.frame);
    if (!frame) {
        return; // a malformed frame is not accepted
    }
    const MacAddress destination = frame.value().header.destination;
    // Broadcast is a multicast address too; it is named for clarity.
    if (destination == own || is_broadcast(destination) || is_multicast(destination)) {
        ++simulation.devices[device].accepted_frames;
    }
}

// Runs the next event. There must be one.
void process_next(Simulation& simulation) {
    Event<detail::SimEvent> event = pop_next(simulation.events);
    if (auto* send = std::get_if<SendFrameEvent>(&event.payload)) {
        handle(simulation, *send);
    } else if (const auto* sender_free = std::get_if<SenderFreeEvent>(&event.payload)) {
        handle(simulation, *sender_free);
    } else if (const auto* arrival = std::get_if<ArrivalEvent>(&event.payload)) {
        handle(simulation, *arrival);
    }
}

} // namespace

Result<Simulation> create_simulation(const NetworkConfig& config) {
    const std::vector<Problem> problems = validate(config);
    if (has_errors(problems)) {
        std::string message = "the network cannot run:";
        for (const Problem& problem : problems) {
            if (problem.severity == Severity::Error) {
                message += ' ';
                message += problem.message;
                message += ';';
            }
        }
        message.pop_back(); // the last ';'
        return Error{message};
    }

    Simulation simulation;
    simulation.config = config;
    simulation.devices.resize(config.devices.size());
    for (std::size_t i = 0; i < config.devices.size(); ++i) {
        simulation.devices[i].attachments.resize(config.devices[i].interfaces.size());
    }
    simulation.links.resize(config.links.size());
    for (std::size_t i = 0; i < config.links.size(); ++i) {
        const LinkConfig& link = config.links[i];
        // validate() has checked that both ends exist; this only keeps a bug in
        // it from becoming an out-of-bounds access.
        const std::optional<std::size_t> a = find_device(config, link.a.device);
        const std::optional<std::size_t> b = find_device(config, link.b.device);
        if (!a.has_value() || !b.has_value()) {
            return Error{"link " + std::to_string(link.id.value) + " names a missing device"};
        }
        simulation.links[i].device_a = *a;
        simulation.links[i].device_b = *b;
        simulation.devices[*a].attachments[link.a.interface_index] = Attachment{i, Direction::AToB};
        simulation.devices[*b].attachments[link.b.interface_index] = Attachment{i, Direction::BToA};
    }
    return simulation;
}

Result<void> schedule_command(Simulation& simulation, SimTime time, const Command& command) {
    const SimTime now = current_time(simulation.events);
    if (time < now) {
        const std::string message = "a command cannot be scheduled at " + std::to_string(time) +
                                    " ns, before the current time " + std::to_string(now) + " ns";
        return Error{message};
    }

    // The only kind of command so far.
    const auto* send_ptr = std::get_if<SendTestFrame>(&command);
    if (send_ptr == nullptr) {
        return Error{"unknown command"};
    }
    const SendTestFrame& send = *send_ptr;
    const std::optional<std::size_t> device = find_device(simulation.config, send.device);
    if (!device) {
        return Error{"device " + std::to_string(send.device.value) + " does not exist"};
    }
    const DeviceConfig& config = simulation.config.devices[*device];
    if (send.interface_index >= config.interfaces.size()) {
        const std::string message = "device " + std::to_string(send.device.value) +
                                    " has no interface " + std::to_string(send.interface_index);
        return Error{message};
    }

    EthernetHeader header;
    header.destination = send.destination;
    header.source = config.interfaces[send.interface_index].mac;
    header.ether_type = EtherTypeLocalExperimental1;
    Result<std::vector<std::uint8_t>> frame = build_ethernet_frame(header, send.payload);
    if (!frame) {
        return frame.error();
    }
    SendFrameEvent event{*device, send.interface_index, std::move(frame.value())};
    schedule(simulation.events, time, detail::SimEvent{std::move(event)});
    return ok();
}

AdvanceResult advance_until(Simulation& simulation, SimTime time, std::uint64_t event_budget) {
    std::uint64_t processed = 0;
    while (true) {
        const std::optional<SimTime> next = next_time(simulation.events);
        if (!next || *next > time) {
            break;
        }
        if (processed == event_budget) {
            return AdvanceResult::BudgetExceeded;
        }
        process_next(simulation);
        ++processed;
    }
    if (time > current_time(simulation.events)) {
        advance_to(simulation.events, time);
    }
    return AdvanceResult::ReachedTime;
}

bool step(Simulation& simulation) {
    if (!next_time(simulation.events)) {
        return false;
    }
    process_next(simulation);
    return true;
}

SimTime current_time(const Simulation& simulation) {
    return current_time(simulation.events);
}

std::optional<SimTime> next_event_time(const Simulation& simulation) {
    return next_time(simulation.events);
}

std::span<const Transmission> transmissions(const Simulation& simulation) {
    return simulation.record;
}

std::optional<std::uint64_t> accepted_frame_count(const Simulation& simulation, DeviceId device) {
    const std::optional<std::size_t> index = find_device(simulation.config, device);
    if (!index.has_value()) {
        return std::nullopt;
    }
    return simulation.devices[*index].accepted_frames;
}

} // namespace netsim
