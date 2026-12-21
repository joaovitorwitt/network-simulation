#include <netsim/assert.hpp>
#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace netsim::design {

std::string no_free_interface_message(const DeviceConfig& device) {
    const std::string refused = "cannot connect \"" + device.name + "\": ";
    switch (device.kind) {
        case DeviceKind::Host:
            return refused + "its only interface already has a cable; remove the cable first";
        case DeviceKind::Switch:
            return refused + "all its ports have a cable; remove one, or give it more ports";
        case DeviceKind::Router:
            return refused + "all its interfaces have a cable; remove one, or give it more "
                             "interfaces";
    }
    return refused + "all its interfaces have a cable";
}

namespace {

// The first byte of every address we make: unicast (I/G bit 0x01 clear) and
// locally administered (U/L bit 0x02 set). See the header.
constexpr std::uint8_t LocalUnicastFirstByte = 0x02;

std::string describe_device(DeviceId id) {
    return "device " + std::to_string(id.value);
}

DeviceConfig* find_device_mutable(Document& doc, DeviceId id) {
    for (DeviceConfig& device : doc.network.devices) {
        if (device.id == id) {
            return &device;
        }
    }
    return nullptr;
}

LinkConfig* find_link_mutable(Document& doc, LinkId id) {
    for (LinkConfig& link : doc.network.links) {
        if (link.id == id) {
            return &link;
        }
    }
    return nullptr;
}

std::string describe_link(LinkId id) {
    return "link " + std::to_string(id.value);
}

bool name_taken(const Document& doc, const std::string& name) {
    return std::ranges::any_of(doc.network.devices,
                               [&](const DeviceConfig& device) { return device.name == name; });
}

// The first of "<prefix>1", "<prefix>2", ... that no device has. At most
// devices.size() names are taken, so one of the first devices.size() + 1 is
// free and the loop always ends.
std::string first_free_name(const Document& doc, std::string_view prefix) {
    for (std::uint32_t n = 1;; ++n) {
        std::string name = std::string{prefix} + std::to_string(n);
        if (!name_taken(doc, name)) {
            return name;
        }
    }
}

// The name of a switch's or a router's interface. A switch's index 0 is "port1":
// ports are numbered from 1, as on its front. A router's is "eth0", as Linux
// numbers them.
std::string interface_name(DeviceKind kind, std::uint32_t interface_index) {
    if (kind == DeviceKind::Switch) {
        return "port" + std::to_string(interface_index + 1);
    }
    return "eth" + std::to_string(interface_index);
}

// The router with this id, to change its routes, or why there is none.
Result<DeviceConfig*> find_router(Document& doc, DeviceId id) {
    DeviceConfig* device = find_device_mutable(doc, id);
    if (device == nullptr) {
        return Error{"cannot change the routes of " + describe_device(id) + ": it does not exist"};
    }
    if (device->kind != DeviceKind::Router) {
        const std::string message = "cannot change the routes of \"" + device->name +
                                    "\": only a router has routes; select a router";
        return Error{message};
    }
    return device;
}

// The route two typed texts describe, or why they cannot be read.
Result<RouteConfig> parse_route(std::string_view destination, std::string_view next_hop) {
    const Result<Ipv4Prefix> prefix = parse_ipv4_prefix(destination);
    if (!prefix) {
        return prefix.error();
    }
    const Result<Ipv4Address> address = parse_ipv4_address(next_hop);
    if (!address) {
        return address.error();
    }
    return RouteConfig{.destination = prefix.value(), .next_hop = address.value()};
}

std::string no_route(const DeviceConfig& router, std::size_t index) {
    return "\"" + router.name + "\" has no route " + std::to_string(index);
}

// Takes the next device id; asserts that one is left.
DeviceId take_device_id(Document& doc) {
    NETSIM_CORE_ASSERT(doc.next_device_id.value != std::numeric_limits<std::uint32_t>::max(),
                       "no device ids left");
    const DeviceId id = doc.next_device_id;
    ++doc.next_device_id.value;
    return id;
}

// Adds a link between two interfaces already checked to exist and be free.
LinkId add_link(Document& doc, LinkEndpoint a, LinkEndpoint b) {
    NETSIM_CORE_ASSERT(doc.next_link_id.value != std::numeric_limits<std::uint32_t>::max(),
                       "connect: no link ids left");
    LinkConfig link;
    link.id = doc.next_link_id;
    link.a = a;
    link.b = b;
    doc.network.links.push_back(link);
    ++doc.next_link_id.value;
    return link.id;
}

// Why one end of a new link cannot be used, or nothing when it can.
std::optional<std::string> end_problem(const Document& doc, const DeviceConfig& device,
                                       std::uint32_t interface_index) {
    if (interface_index >= device.interfaces.size()) {
        return "\"" + device.name + "\" has no interface " + std::to_string(interface_index);
    }
    if (link_at(doc, device.id, interface_index) != nullptr) {
        return device.interfaces[interface_index].name + " of \"" + device.name +
               "\" already has a cable";
    }
    return std::nullopt;
}

// The index of the device's first interface with no link, if any.
std::optional<std::uint32_t> first_free_interface(const Document& doc, const DeviceConfig& device) {
    const auto count = static_cast<std::uint32_t>(device.interfaces.size());
    for (std::uint32_t index = 0; index < count; ++index) {
        if (link_at(doc, device.id, index) == nullptr) {
            return index;
        }
    }
    return std::nullopt;
}

bool touches(const LinkConfig& link, DeviceId device) {
    return link.a.device == device || link.b.device == device;
}

} // namespace

MacAddress interface_mac(DeviceId device, std::uint32_t interface_index) {
    NETSIM_CORE_ASSERT(interface_index <= std::numeric_limits<std::uint8_t>::max(),
                       "interface_mac: the interface index must fit in one byte");
    const std::uint32_t id = device.value;
    MacAddress mac;
    mac.bytes[0] = LocalUnicastFirstByte;
    mac.bytes[1] = static_cast<std::uint8_t>(id >> 24U);
    mac.bytes[2] = static_cast<std::uint8_t>(id >> 16U);
    mac.bytes[3] = static_cast<std::uint8_t>(id >> 8U);
    mac.bytes[4] = static_cast<std::uint8_t>(id);
    mac.bytes[5] = static_cast<std::uint8_t>(interface_index);
    return mac;
}

const DeviceConfig* find_device(const Document& doc, DeviceId id) {
    for (const DeviceConfig& device : doc.network.devices) {
        if (device.id == id) {
            return &device;
        }
    }
    return nullptr;
}

const LinkConfig* find_link(const Document& doc, LinkId id) {
    for (const LinkConfig& link : doc.network.links) {
        if (link.id == id) {
            return &link;
        }
    }
    return nullptr;
}

const LinkConfig* link_at(const Document& doc, DeviceId device, std::uint32_t interface_index) {
    for (const LinkConfig& link : doc.network.links) {
        if ((link.a.device == device && link.a.interface_index == interface_index) ||
            (link.b.device == device && link.b.interface_index == interface_index)) {
            return &link;
        }
    }
    return nullptr;
}

DeviceId add_host(Document& doc, Position position) {
    DeviceConfig device;
    device.kind = DeviceKind::Host;
    device.name = first_free_name(doc, "PC-");
    device.id = take_device_id(doc);
    device.interfaces.push_back({"eth0", interface_mac(device.id, 0), std::nullopt});

    const DeviceId id = device.id;
    doc.network.devices.push_back(std::move(device));
    doc.positions[id] = position;
    return id;
}

DeviceId add_switch(Document& doc, Position position) {
    DeviceConfig device;
    device.kind = DeviceKind::Switch;
    device.name = first_free_name(doc, "SW-");
    device.id = take_device_id(doc);
    for (std::uint32_t index = 0; index < SwitchDefaultPortCount; ++index) {
        device.interfaces.push_back(
            {interface_name(device.kind, index), interface_mac(device.id, index), std::nullopt});
    }

    const DeviceId id = device.id;
    doc.network.devices.push_back(std::move(device));
    doc.positions[id] = position;
    return id;
}

DeviceId add_router(Document& doc, Position position) {
    DeviceConfig device;
    device.kind = DeviceKind::Router;
    device.name = first_free_name(doc, "R-");
    device.id = take_device_id(doc);
    for (std::uint32_t index = 0; index < RouterDefaultInterfaceCount; ++index) {
        device.interfaces.push_back(
            {interface_name(device.kind, index), interface_mac(device.id, index), std::nullopt});
    }

    const DeviceId id = device.id;
    doc.network.devices.push_back(std::move(device));
    doc.positions[id] = position;
    return id;
}

Result<void> set_interface_count(Document& doc, DeviceId device, std::uint32_t count) {
    DeviceConfig* target = find_device_mutable(doc, device);
    if (target == nullptr) {
        const std::string message =
            "cannot change the interfaces of " + describe_device(device) + ": it does not exist";
        return Error{message};
    }
    if (target->kind == DeviceKind::Host) {
        const std::string message = "cannot change the interfaces of \"" + target->name +
                                    "\": a host has exactly one interface";
        return Error{message};
    }
    const bool is_switch = target->kind == DeviceKind::Switch;
    const std::uint32_t min = is_switch ? SwitchMinPortCount : RouterMinInterfaceCount;
    const std::uint32_t max = is_switch ? SwitchMaxPortCount : RouterMaxInterfaceCount;
    std::string what = is_switch ? " port" : " interface";
    if (count != 1) {
        what += 's';
    }
    const std::string refused =
        "cannot give \"" + target->name + "\" " + std::to_string(count) + what + ": ";
    if (count < min || count > max) {
        const std::string message = refused + (is_switch ? "a switch" : "a router") + " has from " +
                                    std::to_string(min) + " to " + std::to_string(max) +
                                    (is_switch ? " ports" : " interfaces") +
                                    "; type a number in that range";
        return Error{message};
    }
    const auto current = static_cast<std::uint32_t>(target->interfaces.size());
    // The ports that would go: the first one with a cable is named, so the
    // user knows which cable to remove.
    for (std::uint32_t index = count; index < current; ++index) {
        if (link_at(doc, device, index) != nullptr) {
            const std::string message =
                refused + target->interfaces[index].name +
                " has a cable: remove the cable first, or choose a larger count";
            return Error{message};
        }
    }
    if (count < current) {
        target->interfaces.resize(count);
    }
    for (std::uint32_t index = current; index < count; ++index) {
        target->interfaces.push_back(
            {interface_name(target->kind, index), interface_mac(device, index), std::nullopt});
    }
    return ok();
}

Result<void> move_device(Document& doc, DeviceId device, Position position) {
    if (find_device(doc, device) == nullptr) {
        return Error{"cannot move " + describe_device(device) + ": it does not exist"};
    }
    doc.positions[device] = position;
    return ok();
}

Result<void> rename_device(Document& doc, DeviceId device, std::string name) {
    DeviceConfig* target = find_device_mutable(doc, device);
    if (target == nullptr) {
        return Error{"cannot rename " + describe_device(device) + ": it does not exist"};
    }
    if (name.empty()) {
        return Error{"cannot rename \"" + target->name + "\": the name is empty; type a name"};
    }
    if (name == target->name) {
        return ok();
    }
    if (name_taken(doc, name)) {
        std::string message = "cannot rename \"" + target->name + "\" to \"" + name;
        message += "\": another device has this name; choose a different one";
        return Error{std::move(message)};
    }
    target->name = std::move(name);
    return ok();
}

Result<void> remove_device(Document& doc, DeviceId device) {
    if (find_device(doc, device) == nullptr) {
        return Error{"cannot remove " + describe_device(device) + ": it does not exist"};
    }
    std::erase_if(doc.network.links, [&](const LinkConfig& link) { return touches(link, device); });
    std::erase_if(doc.network.devices,
                  [&](const DeviceConfig& config) { return config.id == device; });
    doc.positions.erase(device);
    return ok();
}

Result<LinkId> connect(Document& doc, DeviceId a, DeviceId b) {
    const DeviceConfig* device_a = find_device(doc, a);
    if (device_a == nullptr) {
        return Error{"cannot connect " + describe_device(a) + ": it does not exist"};
    }
    const DeviceConfig* device_b = find_device(doc, b);
    if (device_b == nullptr) {
        return Error{"cannot connect " + describe_device(b) + ": it does not exist"};
    }
    if (a == b) {
        const std::string message = "cannot connect \"" + device_a->name +
                                    "\" to itself; click a different device for the other end";
        return Error{message};
    }
    const std::optional<std::uint32_t> interface_a = first_free_interface(doc, *device_a);
    if (!interface_a) {
        return Error{no_free_interface_message(*device_a)};
    }
    const std::optional<std::uint32_t> interface_b = first_free_interface(doc, *device_b);
    if (!interface_b) {
        return Error{no_free_interface_message(*device_b)};
    }
    return add_link(doc, {a, *interface_a}, {b, *interface_b});
}

Result<LinkId> connect(Document& doc, LinkEndpoint a, LinkEndpoint b) {
    const DeviceConfig* device_a = find_device(doc, a.device);
    if (device_a == nullptr) {
        return Error{"cannot connect " + describe_device(a.device) + ": it does not exist"};
    }
    const DeviceConfig* device_b = find_device(doc, b.device);
    if (device_b == nullptr) {
        return Error{"cannot connect " + describe_device(b.device) + ": it does not exist"};
    }
    if (a.device == b.device) {
        const std::string message = "cannot connect \"" + device_a->name +
                                    "\" to itself; click a different device for the other end";
        return Error{message};
    }
    if (std::optional<std::string> problem = end_problem(doc, *device_a, a.interface_index)) {
        return Error{"cannot connect: " + *problem};
    }
    if (std::optional<std::string> problem = end_problem(doc, *device_b, b.interface_index)) {
        return Error{"cannot connect: " + *problem};
    }
    return add_link(doc, a, b);
}

Result<void> remove_link(Document& doc, LinkId link) {
    if (find_link(doc, link) == nullptr) {
        return Error{"cannot remove link " + std::to_string(link.value) + ": it does not exist"};
    }
    std::erase_if(doc.network.links, [&](const LinkConfig& config) { return config.id == link; });
    return ok();
}

Result<void> set_interface_ipv4(Document& doc, DeviceId device, std::uint32_t interface_index,
                                std::optional<Ipv4Prefix> ipv4) {
    DeviceConfig* target = find_device_mutable(doc, device);
    if (target == nullptr) {
        const std::string message =
            "cannot set the address of " + describe_device(device) + ": it does not exist";
        return Error{message};
    }
    if (target->kind == DeviceKind::Switch) {
        const std::string message =
            "cannot set the address of \"" + target->name + "\": a switch has no IPv4 address";
        return Error{message};
    }
    if (interface_index >= target->interfaces.size()) {
        const std::string message = "cannot set the address of \"" + target->name +
                                    "\": it has no interface " + std::to_string(interface_index);
        return Error{message};
    }
    if (ipv4.has_value() && ipv4->length > Ipv4MaxPrefixLength) {
        const std::string message =
            "cannot set the address of \"" + target->name + "\": a prefix is at most 32 bits long";
        return Error{message};
    }
    target->interfaces[interface_index].ipv4 = ipv4;
    return ok();
}

Result<void> set_default_gateway(Document& doc, DeviceId device,
                                 std::optional<Ipv4Address> gateway) {
    DeviceConfig* target = find_device_mutable(doc, device);
    if (target == nullptr) {
        const std::string message =
            "cannot set the gateway of " + describe_device(device) + ": it does not exist";
        return Error{message};
    }
    if (target->kind == DeviceKind::Switch) {
        const std::string message =
            "cannot set the gateway of \"" + target->name + "\": a switch has no default gateway";
        return Error{message};
    }
    if (target->kind == DeviceKind::Router) {
        const std::string message = "cannot set the gateway of \"" + target->name +
                                    "\": a router has a route to 0.0.0.0/0 instead";
        return Error{message};
    }
    target->default_gateway = gateway;
    return ok();
}

Result<void> add_route(Document& doc, DeviceId router, std::string_view destination,
                       std::string_view next_hop) {
    Result<DeviceConfig*> target = find_router(doc, router);
    if (!target) {
        return target.error();
    }
    const Result<RouteConfig> route = parse_route(destination, next_hop);
    if (!route) {
        return route.error();
    }
    target.value()->routes.push_back(route.value());
    return ok();
}

Result<void> set_route(Document& doc, DeviceId router, std::size_t index,
                       std::string_view destination, std::string_view next_hop) {
    Result<DeviceConfig*> target = find_router(doc, router);
    if (!target) {
        return target.error();
    }
    std::vector<RouteConfig>& routes = target.value()->routes;
    if (index >= routes.size()) {
        return Error{no_route(*target.value(), index)};
    }
    const Result<RouteConfig> route = parse_route(destination, next_hop);
    if (!route) {
        return route.error();
    }
    routes[index] = route.value();
    return ok();
}

Result<void> remove_route(Document& doc, DeviceId router, std::size_t index) {
    Result<DeviceConfig*> target = find_router(doc, router);
    if (!target) {
        return target.error();
    }
    std::vector<RouteConfig>& routes = target.value()->routes;
    if (index >= routes.size()) {
        return Error{no_route(*target.value(), index)};
    }
    routes.erase(routes.begin() + static_cast<std::ptrdiff_t>(index));
    return ok();
}

Result<void> set_link_speed(Document& doc, LinkId link, LinkSpeed speed) {
    LinkConfig* target = find_link_mutable(doc, link);
    if (target == nullptr) {
        return Error{"cannot set the speed of " + describe_link(link) + ": it does not exist"};
    }
    switch (speed) {
        case LinkSpeed::Mbps10:
        case LinkSpeed::Mbps100:
        case LinkSpeed::Mbps1000:
            target->speed = speed;
            return ok();
    }
    const std::string message = "cannot set the speed of " + describe_link(link) + " to " +
                                std::to_string(static_cast<unsigned>(speed)) +
                                " Mb/s: it must be 10, 100 or 1000";
    return Error{message};
}

Result<void> set_propagation_delay(Document& doc, LinkId link, SimTime delay) {
    LinkConfig* target = find_link_mutable(doc, link);
    if (target == nullptr) {
        return Error{"cannot set the delay of " + describe_link(link) + ": it does not exist"};
    }
    if (delay > MaxPropagationDelay) {
        return Error{"cannot set the delay of " + describe_link(link) + ": it is at most 1 s"};
    }
    target->propagation_delay = delay;
    return ok();
}

Result<void> set_queue_capacity(Document& doc, LinkId link, std::uint32_t capacity) {
    LinkConfig* target = find_link_mutable(doc, link);
    if (target == nullptr) {
        return Error{"cannot set the queue of " + describe_link(link) + ": it does not exist"};
    }
    target->queue_capacity = capacity;
    return ok();
}

} // namespace netsim::design
