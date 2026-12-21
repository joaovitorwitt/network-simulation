#pragma once

// The design document: what the editor edits and what a design file holds
// (ADR-0010). It is a NetworkConfig, which the simulation runs, plus what only
// the diagram needs: where each device is drawn.
//
//     Document doc;
//     const DeviceId pc1 = add_host(doc, {0.0f, 0.0f});     // "PC-1"
//     const DeviceId pc2 = add_host(doc, {200.0f, 0.0f});   // "PC-2"
//     Result<LinkId> cable = connect(doc, pc1, pc2);
//     if (!cable) { show(cable.error().message); }
//     validate(doc.network);                                 // no problem
//
//     const DeviceId sw = add_switch(doc, {100.0f, 100.0f}); // "SW-1", port1..port8
//     connect(doc, LinkEndpoint{pc3, 0}, LinkEndpoint{sw, 2}); // into port3
//
// Every change goes through the operations below, never through the fields
// directly. Undo keeps whole copies of the document (history.hpp). Each
// operation that can fail returns a Result, and a failed operation changes
// nothing: it checks everything first and only then edits the document.
//
// Ids come from counters in the document and are never reused, even after a
// removal: a design file or an undo step that names device 3 always means the
// same device (ADR-0010).
//
// MAC addresses. Every interface gets a unicast, locally administered address
// built from its device id and its interface index:
//
//     byte    0     1     2     3     4     5
//            02 | device id (big-endian)  | interface index
//
//     device 1, interface 0  ->  02:00:00:00:01:00
//     device 300, interface 0 -> 02:00:00:01:2c:00
//
// 0x02 has the I/G bit (0x01) clear, so the address names one interface
// (unicast), and the U/L bit (0x02) set, so it is locally administered: it
// does not belong to any manufacturer's range and cannot clash with a real
// card's address (RFC 9542, section 2.1). The same steps always give the same
// addresses, and since device ids are never reused, no two interfaces share
// one.

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace netsim::design {

// Where a device is drawn, in world units, with y growing down (like screen
// coordinates). Floats are fine here: positions never enter the simulation,
// so they cannot break its determinism (ADR-0003).
struct Position {
    float x = 0.0f;
    float y = 0.0f;
    friend constexpr bool operator==(const Position&, const Position&) = default;
};

struct Document {
    NetworkConfig network;
    // One entry per device in network.devices. A std::map, not an
    // unordered_map, so iterating it gives the same order on every machine.
    std::map<DeviceId, Position> positions;
    // The ids the next device and link will get. Ids start at 1.
    DeviceId next_device_id{1};
    LinkId next_link_id{1};
    friend bool operator==(const Document&, const Document&) = default;
};

// The MAC address of interface interface_index of device device (see the
// layout above). interface_index must be below 256.
[[nodiscard]] MacAddress interface_mac(DeviceId device, std::uint32_t interface_index);

// --- Reading -----------------------------------------------------------------

// The device with this id, or nullptr. The pointer is valid until the next
// operation that adds or removes a device.
[[nodiscard]] const DeviceConfig* find_device(const Document& doc, DeviceId id);

// The link with this id, or nullptr. Valid until the next operation that adds
// or removes a link.
[[nodiscard]] const LinkConfig* find_link(const Document& doc, LinkId id);

// The link plugged into this interface, or nullptr when it is free.
[[nodiscard]] const LinkConfig* link_at(const Document& doc, DeviceId device,
                                        std::uint32_t interface_index);

// "cannot connect \"PC-1\": ..." and what to do about it, for a device whose
// interfaces all have a cable. The cable tool shows the same text.
[[nodiscard]] std::string no_free_interface_message(const DeviceConfig& device);

// --- Operations ----------------------------------------------------------------

// Adds a host at position and returns its id. The host is named after the
// first free name among "PC-1", "PC-2", ..., and has one interface, "eth0".
DeviceId add_host(Document& doc, Position position);

// How many ports a new switch has, and how many set_interface_count allows. Eight
// is a common size for a small unmanaged switch and fits on a diagram; 48 is
// the largest common size of a single rack switch.
inline constexpr std::uint32_t SwitchDefaultPortCount = 8;
inline constexpr std::uint32_t SwitchMinPortCount = 2;
inline constexpr std::uint32_t SwitchMaxPortCount = 48;

// Adds a switch at position and returns its id. The switch is named after the
// first free name among "SW-1", "SW-2", ..., and has SwitchDefaultPortCount
// ports named "port1", "port2", ... (numbered from 1, as printed on the front
// of real switches; port1 is interface index 0). A switch has no IPv4 address
// and no default gateway: it forwards frames, it does not send packets.
DeviceId add_switch(Document& doc, Position position);

// How many interfaces a new router has, and how many set_interface_count
// allows. Two is the least that routes between two subnets; 16 is plenty for a
// diagram.
inline constexpr std::uint32_t RouterDefaultInterfaceCount = 2;
inline constexpr std::uint32_t RouterMinInterfaceCount = 2;
inline constexpr std::uint32_t RouterMaxInterfaceCount = 16;

// Adds a router at position and returns its id. The router is named after the
// first free name among "R-1", "R-2", ..., and has RouterDefaultInterfaceCount
// interfaces named "eth0", "eth1", ..., without addresses (validate() warns
// about each cabled or not, until it is set) and without static routes. A
// router has no default gateway: its default route is a route to 0.0.0.0/0.
DeviceId add_router(Document& doc, Position position);

// Gives a switch count ports, or a router count interfaces, adding or removing
// them at the end: the ones that stay keep their names, addresses and cables.
// Fails when the device does not exist or is a host (which keeps its one
// interface), when count is outside the limits of its kind, or when an
// interface that would go has a cable ("port7 has a cable: remove it first").
Result<void> set_interface_count(Document& doc, DeviceId device, std::uint32_t count);

// Moves a device. Fails when it does not exist.
Result<void> move_device(Document& doc, DeviceId device, Position position);

// Renames a device. Fails when it does not exist, when name is empty, or when
// another device already has this name (the CLI and the inspector find devices
// by name, so names must be unique).
Result<void> rename_device(Document& doc, DeviceId device, std::string name);

// Removes a device and every link plugged into it. Fails when it does not
// exist.
Result<void> remove_device(Document& doc, DeviceId device);

// Joins two devices with a new link, with the default speed, delay and queue
// (DefaultLinkSpeed and the others). Each end uses the device's first free
// interface. Fails when a device does not exist, when a and b are the same
// device, or when either has no free interface.
Result<LinkId> connect(Document& doc, DeviceId a, DeviceId b);

// Joins two chosen interfaces with a new link, with the default settings:
// "this cable goes into port 3". Fails when a device does not exist, when both
// ends are on the same device, when an interface does not exist, or when one
// already has a cable.
Result<LinkId> connect(Document& doc, LinkEndpoint a, LinkEndpoint b);

// Removes a link; the two interfaces become free. Fails when it does not exist.
Result<void> remove_link(Document& doc, LinkId link);

// --- Settings ------------------------------------------------------------------
//
// These change one setting. They refuse only values the setting cannot hold
// (a prefix longer than 32 bits, a speed that is not an Ethernet speed);
// values that are possible but wrong for the network, such as 127.0.0.1 or a
// gateway outside every subnet, are accepted and reported by validate(), so
// the editor can show what is wrong next to the design that has it.

// Sets the IPv4 address and prefix of one interface; empty removes it. Fails
// when the device or the interface does not exist, when the device is a
// switch, or when the prefix length is above 32.
Result<void> set_interface_ipv4(Document& doc, DeviceId device, std::uint32_t interface_index,
                                std::optional<Ipv4Prefix> ipv4);

// Sets a host's default gateway; empty removes it. Fails when the device
// does not exist, or is a switch or a router.
Result<void> set_default_gateway(Document& doc, DeviceId device,
                                 std::optional<Ipv4Address> gateway);

// The static routes of a router, kept in the order they were entered (a table
// view may sort them). Both texts are what a person typed: the destination as
// a prefix, "198.51.100.0/24", and the next hop as an address, "192.0.2.254".
// They fail, saying what is wrong, when the text cannot be read, when the
// device does not exist or is not a router, or when there is no route at
// index. A route that can be read but is wrong for the network (host bits set,
// a repeated destination, a next hop on no subnet of the router) is accepted
// and reported by validate().

// Adds a route after the ones the router has.
Result<void> add_route(Document& doc, DeviceId router, std::string_view destination,
                       std::string_view next_hop);

// Replaces the route at index.
Result<void> set_route(Document& doc, DeviceId router, std::size_t index,
                       std::string_view destination, std::string_view next_hop);

// Removes the route at index; the ones after it move up.
Result<void> remove_route(Document& doc, DeviceId router, std::size_t index);

// Sets a link's speed. Fails when the link does not exist, or when speed is not
// one of the LinkSpeed values.
Result<void> set_link_speed(Document& doc, LinkId link, LinkSpeed speed);

// Sets a link's propagation delay. Fails when the link does not exist, or when
// the delay is above MaxPropagationDelay.
Result<void> set_propagation_delay(Document& doc, LinkId link, SimTime delay);

// Sets how many frames may wait to be sent on each side of a link; 0 means a
// frame that finds the cable busy is dropped. Fails when the link does not
// exist.
Result<void> set_queue_capacity(Document& doc, LinkId link, std::uint32_t capacity);

// The longest propagation delay the editor accepts for a link: one second. A
// link to a geostationary satellite, among the longest real ones, takes about
// 0.12 s (36 000 km at the speed of light), so this is plenty, and it keeps
// a mistyped "5000000000000" from making a link that never delivers.
inline constexpr SimTime MaxPropagationDelay = 1 * Second;

} // namespace netsim::design
