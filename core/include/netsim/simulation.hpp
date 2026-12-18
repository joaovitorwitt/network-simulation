#pragma once

// A running network: frames cross links with exact timing (ADR-0009).
//
//     Result<Simulation> created = create_simulation(config);  // copies config
//     if (!created) { show(created.error().message); return; }
//     Simulation& sim = created.value();
//
//     SendTestFrame send{DeviceId{1}, 0, pc2_mac, {'h', 'i'}};
//     Result<void> scheduled = schedule_command(sim, 0, send);
//
//     advance_until(sim, 10 * Microsecond, 1000);  // at most 1000 events
//     for (const Transmission& t : transmissions(sim)) { ... }
//
// The simulation is event-driven: the clock jumps from one event to the next.
// What happens on a cable, for a frame of n bytes (the buffer, from the
// destination address to the end of the padding):
//
//     start                               the first bit leaves the sender
//     start + (n + 12) byte times         the last bit is sent (preamble,
//                                         delimiter and FCS add 12 bytes)
//     ... + propagation delay             the last bit reaches the receiver,
//                                         which only now has the whole frame
//     start + (n + 24) byte times         the sender may start the next frame
//                                         (12 more bytes of interframe gap)
//
// A byte takes 800, 80 or 8 ns at 10, 100 and 1000 Mb/s. Kurose and Ross call
// the first part the transmission delay and the second the propagation delay
// (8th ed., 1.4.1). Each direction of a cable is independent (full duplex) and
// has its own first-in, first-out queue for frames that find the sender busy.
//
// Everything the run does is recorded in an append-only list of transmissions,
// which the editor animates, the inspector shows and the pcap export writes.
// Each frame a switch handles adds a SwitchDecision to a second list, and each
// IPv4 packet a router handles a RouterDecision to a third.

#include <netsim/event_queue.hpp>
#include <netsim/host.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/switch.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace netsim {

// --- Commands -----------------------------------------------------------------

// Sends an Ethernet II frame with EtherType 0x88B5 (Local Experimental 1) and
// this payload from one interface of a device. The source address is the
// interface's MAC address. Payloads shorter than 46 bytes are padded.
struct SendTestFrame {
    DeviceId device;
    std::uint32_t interface_index = 0;
    MacAddress destination;
    std::vector<std::uint8_t> payload; // at most 1500 bytes
};

// Sends an IPv4 packet from a host, as a program on it would through a raw
// socket: the host chooses the interface and the source address, resolves
// the next hop with ARP and fills in the header (host.hpp). A failure is
// reported in send_failures(), at the time the command runs.
struct SendIpv4Packet {
    DeviceId device;
    Ipv4Address destination;
    std::uint8_t protocol = 0;         // such as Ipv4ProtocolIcmp
    std::vector<std::uint8_t> payload; // at most 1480 bytes: 1500 with the header
};

// Something a user does during a run. StartPing is in ping.hpp. Every command
// is done by a host: switches send no frames of their own (switch.hpp), and
// routers only answer (router.hpp).
using Command = std::variant<SendTestFrame, SendIpv4Packet, StartPing>;

// --- The record ---------------------------------------------------------------

// Which way a frame crosses a link: from end a to end b, or the other way.
enum class Direction : std::uint8_t {
    AToB,
    BToA,
};

enum class TransmissionOutcome : std::uint8_t {
    Delivered,           // sent on the cable; it reaches the far end at arrival_time
    DroppedQueueFull,    // the sender was busy and its queue was full
    DroppedNotConnected, // the interface has no cable
};

// One frame that a device tried to send. A delivered frame is recorded when
// its first bit leaves the sender, so its arrival can still be in the future:
// it is in flight between start_time and arrival_time. A cable never loses a
// frame. A dropped frame is recorded when it is dropped.
//
// Whether the receiver accepted the frame is not part of the record: the
// record is what was on the wire, as a capture would show it.
struct Transmission {
    std::uint64_t number = 0; // its position in the record, from 0
    DeviceId sender;
    std::uint32_t interface_index = 0;
    std::optional<LinkId> link; // empty for DroppedNotConnected
    Direction direction = Direction::AToB;
    SimTime start_time = 0;              // or when it was dropped
    std::optional<SimTime> arrival_time; // empty when dropped
    std::vector<std::uint8_t> frame;     // the buffer, from the destination address
    TransmissionOutcome outcome = TransmissionOutcome::Delivered;
    // For a frame a switch sent: its decision in switch_decisions(), which says
    // whether the frame was flooded or forwarded and why; a switch's copies of
    // one frame share the decision. For a packet a router forwarded: its
    // decision in router_decisions(). Empty for frames a host sent, and for
    // the ARP packets and replies of a router.
    std::optional<std::uint64_t> decision;

    friend bool operator==(const Transmission&, const Transmission&) = default;
};

// --- Internal state -------------------------------------------------------------

// Read the simulation only through the functions below; these types can change.
namespace detail {

// A command whose time has come. The frame is built when the command is
// scheduled, so a bad command is refused at once.
struct SendFrameEvent {
    std::size_t device = 0; // index in config.devices
    std::uint32_t interface_index = 0;
    std::vector<std::uint8_t> frame;
    std::optional<std::uint64_t> decision; // Transmission::decision
};

// A frame waiting in a sender's queue.
struct QueuedFrame {
    std::vector<std::uint8_t> frame;
    std::optional<std::uint64_t> decision; // Transmission::decision
};

// The sender on one direction of a link has finished its frame and its
// interframe gap, and may send the next waiting frame.
struct SenderFreeEvent {
    std::size_t link = 0; // index in config.links
    Direction direction = Direction::AToB;
};

// The last bit of a delivered frame reaches the receiver.
struct ArrivalEvent {
    std::size_t transmission = 0; // index in the record
    std::size_t link = 0;         // index in config.links
    Direction direction = Direction::AToB;
};

// A SendIpv4Packet command whose time has come.
struct SendIpv4Event {
    std::size_t device = 0; // index in config.devices
    Ipv4Address destination;
    std::uint8_t protocol = 0;
    std::vector<std::uint8_t> payload;
};

// A StartPing command whose time has come.
struct StartPingEvent {
    std::size_t device = 0; // index in config.devices
    StartPing ping;
};

// A timer that a host set (host.hpp).
struct HostTimerEvent {
    std::size_t device = 0; // index in config.devices
    HostTimer timer;
};

using SimEvent = std::variant<SendFrameEvent, SenderFreeEvent, ArrivalEvent, SendIpv4Event,
                              StartPingEvent, HostTimerEvent>;

// One direction of a link: the sending end's state.
struct Channel {
    bool busy = false;
    std::deque<QueuedFrame> waiting; // first in, first out
    std::uint64_t dropped = 0;       // frames that found the queue full
};

struct LinkState {
    std::size_t device_a = 0; // index in config.devices of end a
    std::size_t device_b = 0;
    Channel a_to_b;
    Channel b_to_a;
};

// Where an interface's cable goes.
struct Attachment {
    std::size_t link = 0;
    Direction direction = Direction::AToB; // the direction in which it sends
};

struct DeviceState {
    // One entry per interface, empty when no cable is attached.
    std::vector<std::optional<Attachment>> attachments;
    std::uint64_t accepted_frames = 0;
    // What the device remembers, by its kind. A variant holds exactly one of
    // them, so a switch cannot have an ARP cache by mistake, and
    // std::get_if says which one it is.
    std::variant<HostState, SwitchState, RouterState> state;
};

} // namespace detail

struct Simulation {
    NetworkConfig config;                     // a copy: the design can change meanwhile
    std::vector<detail::DeviceState> devices; // parallel to config.devices
    std::vector<detail::LinkState> links;     // parallel to config.links
    EventQueue<detail::SimEvent> events;
    std::vector<Transmission> record;
    std::vector<SendFailure> failures;            // in the order they happened
    std::vector<SwitchDecision> decisions;        // every frame switches handled, in order
    std::vector<RouterDecision> router_decisions; // every IPv4 packet routers handled
};

// --- Running ------------------------------------------------------------------

// Starts a run of a copy of `config`, at time zero. Fails, with the error
// messages of validate(), when the network has errors.
[[nodiscard]] Result<Simulation> create_simulation(const NetworkConfig& config);

// Schedules a command to run at `time`. Fails when `time` is before the current
// time, when the device or the interface does not exist, when the device is
// not a host (switches and routers take no commands), or when the payload
// is too long: 1500 bytes for a test frame, 1480 for an IPv4 packet. A ping is
// also refused for the reasons in ping.hpp. Whether a packet can reach its
// destination is only known when it runs.
[[nodiscard]] Result<void> schedule_command(Simulation& simulation, SimTime time,
                                            const Command& command);

enum class AdvanceResult : std::uint8_t {
    ReachedTime,    // every event up to the time was processed
    BudgetExceeded, // events up to the time are left; call again to continue
};

// Processes every event up to and including `time`, but at most `event_budget`
// of them. When it gets there, the current time becomes `time` (if that is
// later), so commands can no longer be scheduled before it.
AdvanceResult advance_until(Simulation& simulation, SimTime time, std::uint64_t event_budget);

// Processes exactly one event. Returns false when no event was waiting.
bool step(Simulation& simulation);

// The time of the last event processed, or the time advance_until reached.
[[nodiscard]] SimTime current_time(const Simulation& simulation);

// The time of the next event, or empty when nothing is left to do.
[[nodiscard]] std::optional<SimTime> next_event_time(const Simulation& simulation);

// Everything sent so far, in order. The span is valid until the simulation
// changes.
[[nodiscard]] std::span<const Transmission> transmissions(const Simulation& simulation);

// How many frames a device's network cards accepted. A card accepts frames
// addressed to its own MAC address, to broadcast or to a multicast group, and
// ignores the others. A switch's ports accept every frame (they listen in
// promiscuous mode). Empty when the device is not in the network.
[[nodiscard]] std::optional<std::uint64_t> accepted_frame_count(const Simulation& simulation,
                                                                DeviceId device);

// Packets that hosts could not send, in the order it happened. The span is
// valid until the simulation changes.
[[nodiscard]] std::span<const SendFailure> send_failures(const Simulation& simulation);

// The ARP cache of a host or a router, sorted by interface and then by
// address, for the editor to show. Empty when the device is not in the network
// or is a switch. The span is valid until the simulation changes.
[[nodiscard]] std::optional<std::span<const ArpEntry>> arp_cache(const Simulation& simulation,
                                                                 DeviceId device);

// What a host or a router counted as an endpoint. Empty when the device is not
// in the network or is a switch.
[[nodiscard]] std::optional<HostCounters> host_counters(const Simulation& simulation,
                                                        DeviceId device);

// A host's pings, in the order they started, with every request sent so far.
// Empty when the device is not in the network or is not a host. The span is
// valid until the simulation changes.
[[nodiscard]] std::optional<std::span<const PingRun>> ping_runs(const Simulation& simulation,
                                                                DeviceId device);

// A switch's table as it stands at the current time, sorted by MAC address,
// without expired entries. Empty when the device is not in the network or is
// not a switch.
[[nodiscard]] std::optional<std::vector<SwitchEntry>> switch_table(const Simulation& simulation,
                                                                   DeviceId device);

// Every frame that switches handled, in the order they handled them. The span
// is valid until the simulation changes.
[[nodiscard]] std::span<const SwitchDecision> switch_decisions(const Simulation& simulation);

// Every IPv4 packet that routers handled, in order (router.hpp). The span is
// valid until the simulation changes.
[[nodiscard]] std::span<const RouterDecision> router_decisions(const Simulation& simulation);

// What a router counted while forwarding. Empty when the device is not in the
// network or is not a router.
[[nodiscard]] std::optional<RouterCounters> router_counters(const Simulation& simulation,
                                                            DeviceId device);

// --- Queues -------------------------------------------------------------------

// One direction of a link as it stands now, from the sending end. A frame
// that finds the sender busy waits in its queue; one that finds the queue
// full is dropped (Kurose and Ross, 8th ed., 1.4.2: the waiting is queuing
// delay, the drop is packet loss). During a broadcast storm the queues of a
// loop fill up and stay full.
struct QueueView {
    LinkId link;
    Direction direction = Direction::AToB;
    DeviceId sender; // the device at the sending end
    std::uint32_t sender_interface = 0;
    bool sending = false;       // a frame or its interframe gap is on the wire
    std::uint32_t waiting = 0;  // frames in the queue, not counting the one being sent
    std::uint32_t capacity = 0; // the link's queue_capacity
    std::uint64_t dropped = 0;  // frames dropped because the queue was full, since the start
    friend bool operator==(const QueueView&, const QueueView&) = default;
};

// Every direction of every link: the links in list order, a to b before b to
// a. For the editor to draw.
[[nodiscard]] std::vector<QueueView> queue_views(const Simulation& simulation);

// One direction of one link. Empty when the link is not in the network.
[[nodiscard]] std::optional<QueueView> queue_view(const Simulation& simulation, LinkId link,
                                                  Direction direction);

} // namespace netsim
