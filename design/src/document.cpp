#include <netsim/assert.hpp>
#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace netsim::design {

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

// The first of "PC-1", "PC-2", ... that no device has. At most
// devices.size() names are taken, so one of the first devices.size() + 1 is
// free and the loop always ends.
std::string first_free_host_name(const Document& doc) {
    for (std::uint32_t n = 1;; ++n) {
        std::string name = "PC-" + std::to_string(n);
        if (!name_taken(doc, name)) {
            return name;
        }
    }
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
    NETSIM_CORE_ASSERT(doc.next_device_id.value != std::numeric_limits<std::uint32_t>::max(),
                       "add_host: no device ids left");
    const DeviceId id = doc.next_device_id;

    DeviceConfig device;
    device.id = id;
    device.kind = DeviceKind::Host;
    device.name = first_free_host_name(doc);
    device.interfaces.push_back({"eth0", interface_mac(id, 0), std::nullopt});

    doc.network.devices.push_back(std::move(device));
    doc.positions[id] = position;
    ++doc.next_device_id.value;
    return id;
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
        return Error{"cannot rename " + describe_device(device) + ": the name is empty"};
    }
    if (name == target->name) {
        return ok();
    }
    if (name_taken(doc, name)) {
        std::string message = "cannot rename " + describe_device(device) + " to \"" + name;
        message += "\": another device has this name";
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
        return Error{"cannot connect \"" + device_a->name + "\" to itself"};
    }
    const std::optional<std::uint32_t> interface_a = first_free_interface(doc, *device_a);
    if (!interface_a) {
        return Error{"cannot connect \"" + device_a->name + "\": all its interfaces are in use"};
    }
    const std::optional<std::uint32_t> interface_b = first_free_interface(doc, *device_b);
    if (!interface_b) {
        return Error{"cannot connect \"" + device_b->name + "\": all its interfaces are in use"};
    }
    NETSIM_CORE_ASSERT(doc.next_link_id.value != std::numeric_limits<std::uint32_t>::max(),
                       "connect: no link ids left");

    LinkConfig link;
    link.id = doc.next_link_id;
    link.a = {a, *interface_a};
    link.b = {b, *interface_b};
    doc.network.links.push_back(link);
    ++doc.next_link_id.value;
    return link.id;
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
    target->default_gateway = gateway;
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
