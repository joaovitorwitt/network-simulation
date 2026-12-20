#include <netsim/assert.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/event_queue.hpp>
#include <netsim/host.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <algorithm>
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

// The endpoint state of a host or a router (whose ARP caches, counters and
// timers are a host's, router.hpp), or nullptr for a switch. Commands are only
// ever scheduled for hosts (schedule_command); timers for hosts and routers.
detail::HostState* host_state(Simulation& simulation, std::size_t device) {
    detail::DeviceState& state = simulation.devices[device];
    if (auto* router = std::get_if<detail::RouterState>(&state.state)) {
        return &router->endpoint;
    }
    return std::get_if<detail::HostState>(&state.state);
}

const detail::HostState* host_state(const Simulation& simulation, std::size_t device) {
    const detail::DeviceState& state = simulation.devices[device];
    if (const auto* router = std::get_if<detail::RouterState>(&state.state)) {
        return &router->endpoint;
    }
    return std::get_if<detail::HostState>(&state.state);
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
    t.decision = send.decision;
    simulation.record.push_back(std::move(t));
}

// Puts a frame on the cable now. The sender must be free.
void start_transmission(Simulation& simulation, std::size_t link, Direction direction,
                        detail::QueuedFrame queued) {
    std::vector<std::uint8_t>& frame = queued.frame;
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
    t.decision = queued.decision;
    simulation.record.push_back(std::move(t));

    channel.busy = true;
    const ArrivalEvent arrives{simulation.record.size() - 1, link, direction};
    schedule(simulation.events, arrival, detail::SimEvent{arrives});
    schedule(simulation.events, free_again, detail::SimEvent{SenderFreeEvent{link, direction}});
}

// A device hands a frame to one of its interfaces: it goes on the cable now,
// waits in the queue, or is dropped.
void send_frame(Simulation& simulation, SendFrameEvent& send) {
    const std::optional<Attachment> attachment =
        simulation.devices[send.device].attachments[send.interface_index];
    if (!attachment) {
        record_drop(simulation, send, std::nullopt, TransmissionOutcome::DroppedNotConnected);
        return;
    }
    Channel& channel = channel_of(simulation, attachment->link, attachment->direction);
    if (!channel.busy) {
        start_transmission(simulation, attachment->link, attachment->direction,
                           detail::QueuedFrame{std::move(send.frame), send.decision});
        return;
    }
    // The capacity counts frames waiting, not the one being sent.
    const std::uint32_t capacity = simulation.config.links[attachment->link].queue_capacity;
    if (channel.waiting.size() < capacity) {
        channel.waiting.push_back(detail::QueuedFrame{std::move(send.frame), send.decision});
        return;
    }
    ++channel.dropped;
    record_drop(simulation, send, attachment, TransmissionOutcome::DroppedQueueFull);
}

// A packet a router was forwarding has waited three seconds for ARP in vain.
// Its second decision repeats the first, with the new time and action.
void record_next_hop_unreachable(Simulation& simulation, std::size_t device,
                                 const detail::FailedForward& failed) {
    const std::uint64_t decision = failed.decision;
    auto* router = std::get_if<detail::RouterState>(&simulation.devices[device].state);
    const bool known = router != nullptr && decision < simulation.router_decisions.size();
    NETSIM_CORE_ASSERT(known, "a forwarded packet points to no router decision");
    if (!known) {
        return;
    }
    RouterDecision unreachable = simulation.router_decisions[static_cast<std::size_t>(decision)];
    unreachable.time = current_time(simulation.events);
    unreachable.action = RouterAction::NextHopUnreachable;
    unreachable.icmp_error_sent = failed.icmp_error_sent;
    simulation.router_decisions.push_back(unreachable);
    ++router->counters.next_hop_unreachable;
}

// Does what a host or a router asked for, in the order it asked.
void carry_out(Simulation& simulation, std::size_t device, detail::HostActions& actions) {
    for (detail::FrameToSend& frame : actions.frames) {
        SendFrameEvent send{device, frame.interface_index, std::move(frame.frame), frame.decision};
        send_frame(simulation, send);
    }
    for (const detail::TimerToSet& timer : actions.timers) {
        const detail::HostTimerEvent event{device, timer.timer};
        schedule(simulation.events, timer.time, detail::SimEvent{event});
    }
    for (SendFailure& failure : actions.failures) {
        simulation.failures.push_back(std::move(failure));
    }
    for (const detail::FailedForward& failed : actions.unreachable_forwards) {
        record_next_hop_unreachable(simulation, device, failed);
    }
}

void handle(Simulation& simulation, SendFrameEvent& send) {
    send_frame(simulation, send);
}

void handle(Simulation& simulation, const detail::SendIpv4Event& send) {
    detail::HostState* host = host_state(simulation, send.device);
    if (host == nullptr) {
        return;
    }
    detail::HostActions actions;
    detail::OutgoingIpv4 packet;
    packet.destination = send.destination;
    packet.protocol = send.protocol;
    packet.payload = send.payload;
    detail::host_send_ipv4(*host, simulation.config.devices[send.device],
                           current_time(simulation.events), packet, actions);
    carry_out(simulation, send.device, actions);
}

void handle(Simulation& simulation, const detail::StartPingEvent& start) {
    detail::HostState* host = host_state(simulation, start.device);
    if (host == nullptr) {
        return;
    }
    detail::HostActions actions;
    detail::host_start_ping(*host, simulation.config.devices[start.device],
                            current_time(simulation.events), start.ping, actions);
    carry_out(simulation, start.device, actions);
}

void handle(Simulation& simulation, const detail::HostTimerEvent& timer) {
    detail::HostState* host = host_state(simulation, timer.device);
    if (host == nullptr) {
        return;
    }
    detail::HostActions actions;
    detail::host_timer(*host, simulation.config.devices[timer.device],
                       current_time(simulation.events), timer.timer, actions);
    carry_out(simulation, timer.device, actions);
}

void handle(Simulation& simulation, const SenderFreeEvent& sender_free) {
    Channel& channel = channel_of(simulation, sender_free.link, sender_free.direction);
    channel.busy = false;
    if (channel.waiting.empty()) {
        return;
    }
    detail::QueuedFrame next = std::move(channel.waiting.front());
    channel.waiting.pop_front();
    start_transmission(simulation, sender_free.link, sender_free.direction, std::move(next));
}

// Whether a host's or a router's card keeps a frame: one addressed to its own
// MAC address, to broadcast or to a multicast group. It reads the destination
// address and ignores the other frames, as a real card does in hardware
// (Kurose and Ross, 8th ed., 6.4.1). A malformed frame is not accepted.
bool card_accepts(std::span<const std::uint8_t> frame, const MacAddress& own) {
    const Result<EthernetFrame> parsed = parse_ethernet_frame(frame);
    if (!parsed) {
        return false;
    }
    const MacAddress destination = parsed.value().header.destination;
    // Broadcast is a multicast address too; it is named for clarity.
    return destination == own || is_broadcast(destination) || is_multicast(destination);
}

// A whole frame has reached a host.
void host_arrival(Simulation& simulation, const ArrivalEvent& arrival, std::size_t device,
                  std::uint32_t interface_index) {
    detail::HostState* host = host_state(simulation, device);
    if (host == nullptr) {
        return;
    }
    const MacAddress own = simulation.config.devices[device].interfaces[interface_index].mac;

    detail::HostActions actions;
    {
        // The frame is read in place. The host only appends to `actions`, so
        // the record does not change while `t` refers into it.
        const Transmission& t = simulation.record[arrival.transmission];
        if (!card_accepts(t.frame, own)) {
            return;
        }
        ++simulation.devices[device].accepted_frames;
        detail::host_receive_frame(*host, simulation.config.devices[device],
                                   current_time(simulation.events), interface_index, t.frame,
                                   actions);
    }
    carry_out(simulation, device, actions);
}

// A whole frame has reached a router (router.hpp). An IPv4 packet adds a
// decision; a forwarded one leaves in a new frame that points to it.
void router_arrival(Simulation& simulation, const ArrivalEvent& arrival, std::size_t device,
                    std::uint32_t interface_index) {
    auto* router = std::get_if<detail::RouterState>(&simulation.devices[device].state);
    if (router == nullptr) {
        return;
    }
    const DeviceConfig& config = simulation.config.devices[device];

    detail::HostActions actions;
    {
        // Read in place, as in host_arrival.
        const Transmission& t = simulation.record[arrival.transmission];
        if (!card_accepts(t.frame, config.interfaces[interface_index].mac)) {
            return;
        }
        ++simulation.devices[device].accepted_frames;
        const std::uint64_t index = simulation.router_decisions.size();
        std::optional<RouterDecision> decision =
            detail::router_receive_frame(*router, config, current_time(simulation.events),
                                         interface_index, t.frame, index, actions);
        if (decision.has_value()) {
            decision->transmission = arrival.transmission;
            simulation.router_decisions.push_back(*decision);
        }
    }
    carry_out(simulation, device, actions);
}

// A whole frame has reached a switch, which takes every frame (switch.hpp).
// The decision is recorded, then a copy goes to each chosen port, in order.
void switch_arrival(Simulation& simulation, const ArrivalEvent& arrival, std::size_t device,
                    std::uint32_t in_port) {
    detail::DeviceState& state = simulation.devices[device];
    auto* switch_state = std::get_if<detail::SwitchState>(&state.state);
    if (switch_state == nullptr) {
        return;
    }
    std::vector<std::uint32_t> connected_ports;
    for (std::size_t port = 0; port < state.attachments.size(); ++port) {
        if (state.attachments[port].has_value()) {
            connected_ports.push_back(static_cast<std::uint32_t>(port));
        }
    }

    ++state.accepted_frames;
    const SimTime now = current_time(simulation.events);
    const detail::SwitchVerdict verdict =
        detail::switch_receive_frame(*switch_state, now, in_port, connected_ports,
                                     simulation.record[arrival.transmission].frame);

    SwitchDecision decision;
    decision.time = now;
    decision.device = simulation.config.devices[device].id;
    decision.in_port = in_port;
    decision.transmission = arrival.transmission;
    decision.source = verdict.source;
    decision.destination = verdict.destination;
    decision.action = verdict.action;
    decision.learning = verdict.learning;
    decision.out_ports = verdict.out_ports;
    const std::uint64_t decision_index = simulation.decisions.size();
    simulation.decisions.push_back(std::move(decision));

    for (const std::uint32_t port : verdict.out_ports) {
        // A copy, made before send_frame adds to the record (which can move
        // the frame being copied).
        SendFrameEvent send;
        send.device = device;
        send.interface_index = port;
        send.frame = simulation.record[arrival.transmission].frame;
        send.decision = decision_index;
        send_frame(simulation, send);
    }
}

// The last bit of a frame has reached the far end of the link.
void handle(Simulation& simulation, const ArrivalEvent& arrival) {
    const LinkConfig& link = simulation.config.links[arrival.link];
    const detail::LinkState& state = simulation.links[arrival.link];
    const bool to_b = arrival.direction == Direction::AToB;
    const LinkEndpoint& receiver = to_b ? link.b : link.a;
    const std::size_t device = to_b ? state.device_b : state.device_a;

    switch (simulation.config.devices[device].kind) {
        case DeviceKind::Host:
            host_arrival(simulation, arrival, device, receiver.interface_index);
            return;
        case DeviceKind::Router:
            router_arrival(simulation, arrival, device, receiver.interface_index);
            return;
        case DeviceKind::Switch:
            switch_arrival(simulation, arrival, device, receiver.interface_index);
            return;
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
    } else if (const auto* send_ipv4 = std::get_if<detail::SendIpv4Event>(&event.payload)) {
        handle(simulation, *send_ipv4);
    } else if (const auto* start_ping = std::get_if<detail::StartPingEvent>(&event.payload)) {
        handle(simulation, *start_ping);
    } else if (const auto* timer = std::get_if<detail::HostTimerEvent>(&event.payload)) {
        handle(simulation, *timer);
    }
}

// The index of the device that is to carry out a command: it must exist and
// be a host, since switches send nothing of their own and routers only answer.
Result<std::size_t> host_index(const Simulation& simulation, DeviceId id) {
    const std::optional<std::size_t> device = find_device(simulation.config, id);
    if (!device) {
        return Error{"device " + std::to_string(id.value) + " does not exist"};
    }
    const std::string name = "device " + std::to_string(id.value);
    switch (simulation.config.devices[*device].kind) {
        case DeviceKind::Host:
            break;
        case DeviceKind::Switch:
            return Error{name + " is a switch: switches send no frames of their own"};
        case DeviceKind::Router:
            return Error{name + " is a router: routers take no commands, they only answer"};
    }
    return *device;
}

Result<void> schedule_test_frame(Simulation& simulation, SimTime time, const SendTestFrame& send) {
    const Result<std::size_t> device = host_index(simulation, send.device);
    if (!device) {
        return device.error();
    }
    const DeviceConfig& config = simulation.config.devices[device.value()];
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
    SendFrameEvent event;
    event.device = device.value();
    event.interface_index = send.interface_index;
    event.frame = std::move(frame.value());
    schedule(simulation.events, time, detail::SimEvent{std::move(event)});
    return ok();
}

Result<void> schedule_ipv4_packet(Simulation& simulation, SimTime time,
                                  const SendIpv4Packet& send) {
    const Result<std::size_t> device = host_index(simulation, send.device);
    if (!device) {
        return device.error();
    }
    constexpr std::size_t MaxPayload = Ipv4MaxPacketSize - Ipv4HeaderSize;
    if (send.payload.size() > MaxPayload) {
        const std::string message = "an IPv4 payload of " + std::to_string(send.payload.size()) +
                                    " bytes is longer than 1480 bytes";
        return Error{message};
    }
    detail::SendIpv4Event event{device.value(), send.destination, send.protocol, send.payload};
    schedule(simulation.events, time, detail::SimEvent{std::move(event)});
    return ok();
}

// 255.255.255.255, or the broadcast address of one of the device's subnets.
bool is_broadcast_for(const DeviceConfig& config, Ipv4Address address) {
    if (address == Ipv4Address{0xFFFF'FFFFU}) {
        return true;
    }
    // /31 and /32 have no broadcast address (RFC 3021).
    return std::ranges::any_of(config.interfaces, [address](const InterfaceConfig& interface) {
        return interface.ipv4.has_value() && interface.ipv4->length <= 30U &&
               address == broadcast_address(*interface.ipv4);
    });
}

Result<void> schedule_ping(Simulation& simulation, SimTime time, const StartPing& ping) {
    const Result<std::size_t> device = host_index(simulation, ping.device);
    if (!device) {
        return device.error();
    }
    // The same limits as Linux's ping, except that its count has no maximum.
    if (ping.count == 0 || ping.count > PingMaxCount) {
        const std::string message =
            "a ping count of " + std::to_string(ping.count) + " is not between 1 and 65535";
        return Error{message};
    }
    if (ping.ttl == 0) {
        return Error{"a ping TTL of 0 is not between 1 and 255"};
    }
    if (ping.data_size > PingMaxDataSize) {
        const std::string message =
            "ping data of " + std::to_string(ping.data_size) + " bytes is longer than 1472 bytes";
        return Error{message};
    }
    if (is_broadcast_for(simulation.config.devices[device.value()], ping.destination)) {
        const std::string message = to_string(ping.destination) + " is a broadcast address";
        return Error{message};
    }
    detail::StartPingEvent event{device.value(), ping};
    schedule(simulation.events, time, detail::SimEvent{event});
    return ok();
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
        if (config.devices[i].kind == DeviceKind::Switch) {
            simulation.devices[i].state = detail::SwitchState{};
        } else if (config.devices[i].kind == DeviceKind::Router) {
            detail::RouterState router;
            router.table = routing_table(config.devices[i]);
            simulation.devices[i].state = std::move(router);
        }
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

    if (const auto* send_test = std::get_if<SendTestFrame>(&command)) {
        return schedule_test_frame(simulation, time, *send_test);
    }
    if (const auto* send_ipv4 = std::get_if<SendIpv4Packet>(&command)) {
        return schedule_ipv4_packet(simulation, time, *send_ipv4);
    }
    if (const auto* ping = std::get_if<StartPing>(&command)) {
        return schedule_ping(simulation, time, *ping);
    }
    return Error{"unknown command"};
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

std::span<const SendFailure> send_failures(const Simulation& simulation) {
    return simulation.failures;
}

std::optional<std::span<const ArpEntry>> arp_cache(const Simulation& simulation, DeviceId device) {
    const std::optional<std::size_t> index = find_device(simulation.config, device);
    if (!index.has_value()) {
        return std::nullopt;
    }
    const detail::HostState* host = host_state(simulation, *index);
    if (host == nullptr) {
        return std::nullopt;
    }
    return std::span<const ArpEntry>{host->arp_cache};
}

std::optional<HostCounters> host_counters(const Simulation& simulation, DeviceId device) {
    const std::optional<std::size_t> index = find_device(simulation.config, device);
    if (!index.has_value()) {
        return std::nullopt;
    }
    const detail::HostState* host = host_state(simulation, *index);
    if (host == nullptr) {
        return std::nullopt;
    }
    return host->counters;
}

std::optional<std::span<const PingRun>> ping_runs(const Simulation& simulation, DeviceId device) {
    const std::optional<std::size_t> index = find_device(simulation.config, device);
    if (!index.has_value()) {
        return std::nullopt;
    }
    // Hosts only: a router runs no pings.
    const auto* host = std::get_if<detail::HostState>(&simulation.devices[*index].state);
    if (host == nullptr) {
        return std::nullopt;
    }
    return std::span<const PingRun>{host->pings};
}

std::optional<std::vector<SwitchEntry>> switch_table(const Simulation& simulation,
                                                     DeviceId device) {
    const std::optional<std::size_t> index = find_device(simulation.config, device);
    if (!index.has_value()) {
        return std::nullopt;
    }
    const auto* state = std::get_if<detail::SwitchState>(&simulation.devices[*index].state);
    if (state == nullptr) {
        return std::nullopt;
    }
    return detail::live_entries(*state, current_time(simulation.events));
}

std::span<const SwitchDecision> switch_decisions(const Simulation& simulation) {
    return simulation.decisions;
}

std::span<const RouterDecision> router_decisions(const Simulation& simulation) {
    return simulation.router_decisions;
}

std::optional<RouterCounters> router_counters(const Simulation& simulation, DeviceId device) {
    const std::optional<std::size_t> index = find_device(simulation.config, device);
    if (!index.has_value()) {
        return std::nullopt;
    }
    const auto* router = std::get_if<detail::RouterState>(&simulation.devices[*index].state);
    if (router == nullptr) {
        return std::nullopt;
    }
    return router->counters;
}

namespace {

QueueView make_queue_view(const Simulation& simulation, std::size_t link, Direction direction) {
    const LinkConfig& config = simulation.config.links[link];
    const detail::LinkState& state = simulation.links[link];
    const Channel& channel = direction == Direction::AToB ? state.a_to_b : state.b_to_a;
    const LinkEndpoint& sender = direction == Direction::AToB ? config.a : config.b;
    QueueView view;
    view.link = config.id;
    view.direction = direction;
    view.sender = sender.device;
    view.sender_interface = sender.interface_index;
    view.sending = channel.busy;
    // send_frame never lets the queue grow past the capacity, a std::uint32_t.
    view.waiting = static_cast<std::uint32_t>(channel.waiting.size());
    view.capacity = config.queue_capacity;
    view.dropped = channel.dropped;
    return view;
}

} // namespace

std::vector<QueueView> queue_views(const Simulation& simulation) {
    std::vector<QueueView> views;
    views.reserve(2 * simulation.links.size());
    for (std::size_t link = 0; link < simulation.links.size(); ++link) {
        views.push_back(make_queue_view(simulation, link, Direction::AToB));
        views.push_back(make_queue_view(simulation, link, Direction::BToA));
    }
    return views;
}

std::optional<QueueView> queue_view(const Simulation& simulation, LinkId link,
                                    Direction direction) {
    for (std::size_t i = 0; i < simulation.config.links.size(); ++i) {
        if (simulation.config.links[i].id == link) {
            return make_queue_view(simulation, i, direction);
        }
    }
    return std::nullopt;
}

} // namespace netsim
