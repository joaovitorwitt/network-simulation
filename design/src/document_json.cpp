#include <engine/core/result.hpp>
#include <engine/data/json.hpp>
#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace netsim::design {

namespace {

using engine::data::JsonArrayBuilder;
using engine::data::JsonObjectBuilder;
using engine::data::JsonValue;

// The field names, in one place: the writer and the reader must agree.
constexpr std::string_view FormatVersionKey = "format_version";
constexpr std::string_view NextDeviceIdKey = "next_device_id";
constexpr std::string_view NextLinkIdKey = "next_link_id";
constexpr std::string_view DevicesKey = "devices";
constexpr std::string_view LinksKey = "links";
constexpr std::string_view IdKey = "id";
constexpr std::string_view KindKey = "kind";
constexpr std::string_view NameKey = "name";
constexpr std::string_view PositionKey = "position";
constexpr std::string_view XKey = "x";
constexpr std::string_view YKey = "y";
constexpr std::string_view GatewayKey = "default_gateway";
constexpr std::string_view InterfacesKey = "interfaces";
constexpr std::string_view MacKey = "mac";
constexpr std::string_view Ipv4Key = "ipv4";
constexpr std::string_view RoutesKey = "routes";
constexpr std::string_view DestinationKey = "destination";
constexpr std::string_view NextHopKey = "next_hop";
constexpr std::string_view EndAKey = "a";
constexpr std::string_view EndBKey = "b";
constexpr std::string_view DeviceKey = "device";
constexpr std::string_view InterfaceKey = "interface";
constexpr std::string_view SpeedKey = "speed_mbps";
constexpr std::string_view DelayKey = "propagation_delay_ns";
constexpr std::string_view QueueKey = "queue_capacity";

constexpr std::string_view HostKindName = "host";
constexpr std::string_view SwitchKindName = "switch";
constexpr std::string_view RouterKindName = "router";

constexpr std::int64_t MaxId = std::numeric_limits<std::uint32_t>::max();

// --- Between the engine's Result and ours ----------------------------------------
//
// engine::data reports errors as engine::core::Error; this file returns
// netsim::Error. Both carry only a message, so converting is copying it.

Error convert(const engine::core::Error& error) {
    return Error{error.message};
}

template <typename T>
Result<T> convert(engine::core::Result<T> result) {
    if (!result) {
        return convert(result.error());
    }
    return std::move(result.value());
}

// An error about a value of the file, in engine::data's format:
// "lab.json: devices[1].id: <message>".
Error error_at(const JsonValue& value, std::string_view message) {
    return convert(engine::data::json_error(value, message));
}

// --- Writing ------------------------------------------------------------------------

std::string_view kind_name(DeviceKind kind) {
    switch (kind) {
        case DeviceKind::Host:
            return HostKindName;
        case DeviceKind::Switch:
            return SwitchKindName;
        case DeviceKind::Router:
            return RouterKindName;
    }
    // Not a DeviceKind value (a bug elsewhere). The file then reads back as a
    // host, which is not the same document, so document_to_json refuses it.
    return HostKindName;
}

Result<void> write_device(JsonArrayBuilder devices, const Document& doc,
                          const DeviceConfig& device) {
    const auto position = doc.positions.find(device.id);
    if (position == doc.positions.end()) {
        const std::string message =
            "device " + std::to_string(device.id.value) + " has no position in the diagram";
        return Error{message};
    }

    const JsonObjectBuilder object = engine::data::json_push_object(devices);
    engine::data::json_set_integer(object, IdKey, device.id.value);
    engine::data::json_set_string(object, KindKey, kind_name(device.kind));
    engine::data::json_set_string(object, NameKey, device.name);
    const JsonObjectBuilder where = engine::data::json_add_object(object, PositionKey);
    engine::data::json_set_float(where, XKey, position->second.x);
    engine::data::json_set_float(where, YKey, position->second.y);
    if (device.default_gateway.has_value()) {
        engine::data::json_set_string(object, GatewayKey, to_string(*device.default_gateway));
    }
    const JsonArrayBuilder interfaces = engine::data::json_add_array(object, InterfacesKey);
    for (const InterfaceConfig& interface : device.interfaces) {
        const JsonObjectBuilder entry = engine::data::json_push_object(interfaces);
        engine::data::json_set_string(entry, NameKey, interface.name);
        engine::data::json_set_string(entry, MacKey, to_string(interface.mac));
        if (interface.ipv4.has_value()) {
            engine::data::json_set_string(entry, Ipv4Key, to_string(*interface.ipv4));
        }
    }
    if (!device.routes.empty()) {
        const JsonArrayBuilder routes = engine::data::json_add_array(object, RoutesKey);
        for (const RouteConfig& route : device.routes) {
            const JsonObjectBuilder entry = engine::data::json_push_object(routes);
            engine::data::json_set_string(entry, DestinationKey, to_string(route.destination));
            engine::data::json_set_string(entry, NextHopKey, to_string(route.next_hop));
        }
    }
    return ok();
}

// The name of the interface a link end names, or an error when the document
// has no such device or interface (a file names interfaces by name, so such an
// end cannot be written).
Result<std::string> interface_name(const Document& doc, LinkId link, const LinkEndpoint& end) {
    const DeviceConfig* device = find_device(doc, end.device);
    if (device == nullptr || end.interface_index >= device->interfaces.size()) {
        const std::string message = "link " + std::to_string(link.value) +
                                    " is plugged into an interface that does not exist";
        return Error{message};
    }
    return device->interfaces[end.interface_index].name;
}

Result<void> write_end(JsonObjectBuilder link, std::string_view key, const Document& doc, LinkId id,
                       const LinkEndpoint& end) {
    Result<std::string> name = interface_name(doc, id, end);
    if (!name) {
        return name.error();
    }
    const JsonObjectBuilder object = engine::data::json_add_object(link, key);
    engine::data::json_set_integer(object, DeviceKey, end.device.value);
    engine::data::json_set_string(object, InterfaceKey, name.value());
    return ok();
}

Result<void> write_link(JsonArrayBuilder links, const Document& doc, const LinkConfig& link) {
    if (link.propagation_delay > MaxPropagationDelay) {
        const std::string message = "link " + std::to_string(link.id.value) +
                                    " has a delay above one second (MaxPropagationDelay)";
        return Error{message};
    }
    const JsonObjectBuilder object = engine::data::json_push_object(links);
    engine::data::json_set_integer(object, IdKey, link.id.value);
    if (const Result<void> written = write_end(object, EndAKey, doc, link.id, link.a); !written) {
        return written;
    }
    if (const Result<void> written = write_end(object, EndBKey, doc, link.id, link.b); !written) {
        return written;
    }
    engine::data::json_set_integer(object, SpeedKey, static_cast<std::int64_t>(link.speed));
    engine::data::json_set_integer(object, DelayKey,
                                   static_cast<std::int64_t>(link.propagation_delay));
    engine::data::json_set_integer(object, QueueKey, link.queue_capacity);
    return ok();
}

// --- Reading: single values ----------------------------------------------------------

// Checks that object is an object whose fields are all in allowed, each at
// most once. Whether the required ones are there is checked when they are read.
Result<void> check_fields(const JsonValue& object, std::span<const std::string_view> allowed) {
    Result<std::vector<std::string>> keys = convert(engine::data::json_object_keys(object));
    if (!keys) {
        return keys.error();
    }
    const std::vector<std::string>& names = keys.value();
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string& name = names[i];
        if (std::ranges::find(allowed, name) == allowed.end()) {
            return error_at(object, "unknown field \"" + name + "\"");
        }
        const auto earlier = names.begin() + static_cast<std::ptrdiff_t>(i);
        if (std::ranges::find(names.begin(), earlier, name) != earlier) {
            return error_at(object, "field \"" + name + "\" appears twice");
        }
    }
    return ok();
}

Result<JsonValue> field(const JsonValue& object, std::string_view key) {
    return convert(engine::data::json_field(object, key));
}

// An integer field, which must be between min and max.
Result<std::int64_t> integer_field(const JsonValue& object, std::string_view key, std::int64_t min,
                                   std::int64_t max) {
    Result<JsonValue> value = field(object, key);
    if (!value) {
        return value.error();
    }
    Result<std::int64_t> number = convert(engine::data::json_as_integer(value.value()));
    if (!number) {
        return number.error();
    }
    if (number.value() < min || number.value() > max) {
        const std::string message =
            "must be between " + std::to_string(min) + " and " + std::to_string(max);
        return error_at(value.value(), message);
    }
    return number.value();
}

Result<std::uint32_t> id_field(const JsonValue& object, std::string_view key) {
    Result<std::int64_t> id = integer_field(object, key, 1, MaxId);
    if (!id) {
        return id.error();
    }
    return static_cast<std::uint32_t>(id.value());
}

Result<std::string> string_field(const JsonValue& object, std::string_view key) {
    return convert(engine::data::json_get_string(object, key));
}

// A float field. JSON numbers are read as doubles; one too large for a float
// is refused rather than turned into infinity.
Result<float> float_field(const JsonValue& object, std::string_view key) {
    Result<JsonValue> value = field(object, key);
    if (!value) {
        return value.error();
    }
    Result<double> number = convert(engine::data::json_as_number(value.value()));
    if (!number) {
        return number.error();
    }
    constexpr auto Largest = static_cast<double>(std::numeric_limits<float>::max());
    if (number.value() < -Largest || number.value() > Largest) {
        return error_at(value.value(), "is too large");
    }
    return static_cast<float>(number.value());
}

// Text fields parsed by the core (MAC and IPv4 addresses): the core's message
// says what is wrong with the text, this adds where it is.
template <typename T, typename Parse>
Result<T> text_field(const JsonValue& object, std::string_view key, Parse parse) {
    Result<JsonValue> value = field(object, key);
    if (!value) {
        return value.error();
    }
    Result<std::string> text = convert(engine::data::json_as_string(value.value()));
    if (!text) {
        return text.error();
    }
    Result<T> parsed = parse(text.value());
    if (!parsed) {
        return error_at(value.value(), parsed.error().message);
    }
    return parsed.value();
}

// --- Reading: devices and links ---------------------------------------------------------

struct LoadedDevice {
    DeviceConfig config;
    Position position;
};

Result<Position> read_position(const JsonValue& device) {
    Result<JsonValue> object = field(device, PositionKey);
    if (!object) {
        return object.error();
    }
    constexpr std::array<std::string_view, 2> Fields = {XKey, YKey};
    if (const Result<void> checked = check_fields(object.value(), Fields); !checked) {
        return checked.error();
    }
    Result<float> x = float_field(object.value(), XKey);
    if (!x) {
        return x.error();
    }
    Result<float> y = float_field(object.value(), YKey);
    if (!y) {
        return y.error();
    }
    return Position{.x = x.value(), .y = y.value()};
}

Result<InterfaceConfig> read_interface(const JsonValue& object) {
    constexpr std::array<std::string_view, 3> Fields = {NameKey, MacKey, Ipv4Key};
    if (const Result<void> checked = check_fields(object, Fields); !checked) {
        return checked.error();
    }
    InterfaceConfig interface;
    Result<std::string> name = string_field(object, NameKey);
    if (!name) {
        return name.error();
    }
    interface.name = std::move(name.value());
    Result<MacAddress> mac = text_field<MacAddress>(object, MacKey, parse_mac_address);
    if (!mac) {
        return mac.error();
    }
    interface.mac = mac.value();
    if (engine::data::json_has_field(object, Ipv4Key)) {
        Result<Ipv4Prefix> prefix = text_field<Ipv4Prefix>(object, Ipv4Key, parse_ipv4_prefix);
        if (!prefix) {
            return prefix.error();
        }
        interface.ipv4 = prefix.value();
    }
    return interface;
}

Result<std::vector<InterfaceConfig>> read_interfaces(const JsonValue& device, DeviceKind kind) {
    Result<JsonValue> list = field(device, InterfacesKey);
    if (!list) {
        return list.error();
    }
    Result<std::size_t> count = convert(engine::data::json_array_size(list.value()));
    if (!count) {
        return count.error();
    }
    // The same limits as set_interface_count, so every switch a file holds is one
    // the editor could have made.
    if (kind == DeviceKind::Switch &&
        (count.value() < SwitchMinPortCount || count.value() > SwitchMaxPortCount)) {
        const std::string message = "a switch has from " + std::to_string(SwitchMinPortCount) +
                                    " to " + std::to_string(SwitchMaxPortCount) + " ports, not " +
                                    std::to_string(count.value());
        return error_at(list.value(), message);
    }
    if (kind == DeviceKind::Router &&
        (count.value() < RouterMinInterfaceCount || count.value() > RouterMaxInterfaceCount)) {
        const std::string message = "a router has from " + std::to_string(RouterMinInterfaceCount) +
                                    " to " + std::to_string(RouterMaxInterfaceCount) +
                                    " interfaces, not " + std::to_string(count.value());
        return error_at(list.value(), message);
    }
    std::vector<InterfaceConfig> interfaces;
    for (std::size_t i = 0; i < count.value(); ++i) {
        Result<JsonValue> element = convert(engine::data::json_element(list.value(), i));
        if (!element) {
            return element.error();
        }
        // A switch forwards frames without an address of its own.
        if (kind == DeviceKind::Switch && engine::data::json_has_field(element.value(), Ipv4Key)) {
            Result<JsonValue> ipv4 = field(element.value(), Ipv4Key);
            const std::string_view message = "a switch port has no IPv4 address";
            return ipv4 ? error_at(ipv4.value(), message) : ipv4.error();
        }
        Result<InterfaceConfig> interface = read_interface(element.value());
        if (!interface) {
            return interface.error();
        }
        // Link ends name interfaces by name, so a name must be unique on its device.
        const bool repeated = std::ranges::any_of(interfaces, [&](const InterfaceConfig& other) {
            return other.name == interface.value().name;
        });
        if (repeated) {
            const std::string message =
                "another interface of this device has the name \"" + interface.value().name + "\"";
            return error_at(element.value(), message);
        }
        interfaces.push_back(std::move(interface.value()));
    }
    return interfaces;
}

Result<RouteConfig> read_route(const JsonValue& object) {
    constexpr std::array<std::string_view, 2> Fields = {DestinationKey, NextHopKey};
    if (const Result<void> checked = check_fields(object, Fields); !checked) {
        return checked.error();
    }
    Result<Ipv4Prefix> destination =
        text_field<Ipv4Prefix>(object, DestinationKey, parse_ipv4_prefix);
    if (!destination) {
        return destination.error();
    }
    Result<Ipv4Address> next_hop = text_field<Ipv4Address>(object, NextHopKey, parse_ipv4_address);
    if (!next_hop) {
        return next_hop.error();
    }
    return RouteConfig{.destination = destination.value(), .next_hop = next_hop.value()};
}

Result<std::vector<RouteConfig>> read_routes(const JsonValue& device) {
    Result<JsonValue> list = field(device, RoutesKey);
    if (!list) {
        return list.error();
    }
    Result<std::size_t> count = convert(engine::data::json_array_size(list.value()));
    if (!count) {
        return count.error();
    }
    std::vector<RouteConfig> routes;
    for (std::size_t i = 0; i < count.value(); ++i) {
        Result<JsonValue> element = convert(engine::data::json_element(list.value(), i));
        if (!element) {
            return element.error();
        }
        Result<RouteConfig> route = read_route(element.value());
        if (!route) {
            return route.error();
        }
        routes.push_back(route.value());
    }
    return routes;
}

Result<LoadedDevice> read_device(const JsonValue& object) {
    constexpr std::array<std::string_view, 7> Fields = {
        IdKey, KindKey, NameKey, PositionKey, GatewayKey, InterfacesKey, RoutesKey,
    };
    if (const Result<void> checked = check_fields(object, Fields); !checked) {
        return checked.error();
    }
    LoadedDevice device;
    Result<std::uint32_t> id = id_field(object, IdKey);
    if (!id) {
        return id.error();
    }
    device.config.id = DeviceId{id.value()};

    Result<std::string> kind = string_field(object, KindKey);
    if (!kind) {
        return kind.error();
    }
    if (kind.value() == HostKindName) {
        device.config.kind = DeviceKind::Host;
    } else if (kind.value() == SwitchKindName) {
        device.config.kind = DeviceKind::Switch;
    } else if (kind.value() == RouterKindName) {
        device.config.kind = DeviceKind::Router;
    } else {
        Result<JsonValue> kind_value = field(object, KindKey);
        const std::string message = R"(unknown device kind ")" + kind.value() +
                                    R"(" (this version knows "host", "switch" and "router"))";
        return kind_value ? error_at(kind_value.value(), message) : kind_value.error();
    }
    Result<std::string> name = string_field(object, NameKey);
    if (!name) {
        return name.error();
    }
    device.config.name = std::move(name.value());

    Result<Position> position = read_position(object);
    if (!position) {
        return position.error();
    }
    device.position = position.value();

    if (engine::data::json_has_field(object, GatewayKey)) {
        if (device.config.kind != DeviceKind::Host) {
            Result<JsonValue> gateway_value = field(object, GatewayKey);
            const std::string_view message = device.config.kind == DeviceKind::Switch
                                                 ? "a switch has no default gateway"
                                                 : "a router has no default gateway";
            return gateway_value ? error_at(gateway_value.value(), message) : gateway_value.error();
        }
        Result<Ipv4Address> gateway =
            text_field<Ipv4Address>(object, GatewayKey, parse_ipv4_address);
        if (!gateway) {
            return gateway.error();
        }
        device.config.default_gateway = gateway.value();
    }

    Result<std::vector<InterfaceConfig>> interfaces = read_interfaces(object, device.config.kind);
    if (!interfaces) {
        return interfaces.error();
    }
    device.config.interfaces = std::move(interfaces.value());

    if (engine::data::json_has_field(object, RoutesKey)) {
        if (device.config.kind != DeviceKind::Router) {
            Result<JsonValue> routes_value = field(object, RoutesKey);
            const std::string_view message = "only a router has routes";
            return routes_value ? error_at(routes_value.value(), message) : routes_value.error();
        }
        Result<std::vector<RouteConfig>> routes = read_routes(object);
        if (!routes) {
            return routes.error();
        }
        device.config.routes = std::move(routes.value());
    }
    return device;
}

// Reads the "devices" list into doc. Ids must be unique.
Result<void> read_devices(const JsonValue& root, Document& doc) {
    Result<JsonValue> list = field(root, DevicesKey);
    if (!list) {
        return list.error();
    }
    Result<std::size_t> count = convert(engine::data::json_array_size(list.value()));
    if (!count) {
        return count.error();
    }
    for (std::size_t i = 0; i < count.value(); ++i) {
        Result<JsonValue> element = convert(engine::data::json_element(list.value(), i));
        if (!element) {
            return element.error();
        }
        Result<LoadedDevice> device = read_device(element.value());
        if (!device) {
            return device.error();
        }
        const DeviceId id = device.value().config.id;
        if (doc.positions.contains(id)) {
            Result<JsonValue> id_value = field(element.value(), IdKey);
            const std::string message =
                "another device already has the id " + std::to_string(id.value);
            return id_value ? error_at(id_value.value(), message) : id_value.error();
        }
        doc.positions.emplace(id, device.value().position);
        doc.network.devices.push_back(std::move(device.value().config));
    }
    return ok();
}

Result<LinkEndpoint> read_end(const JsonValue& link, std::string_view key, const Document& doc) {
    Result<JsonValue> object = field(link, key);
    if (!object) {
        return object.error();
    }
    constexpr std::array<std::string_view, 2> Fields = {DeviceKey, InterfaceKey};
    if (const Result<void> checked = check_fields(object.value(), Fields); !checked) {
        return checked.error();
    }
    Result<std::uint32_t> id = id_field(object.value(), DeviceKey);
    if (!id) {
        return id.error();
    }
    const DeviceConfig* device = find_device(doc, DeviceId{id.value()});
    if (device == nullptr) {
        Result<JsonValue> device_value = field(object.value(), DeviceKey);
        const std::string message = "no device has id " + std::to_string(id.value());
        return device_value ? error_at(device_value.value(), message) : device_value.error();
    }
    Result<std::string> name = string_field(object.value(), InterfaceKey);
    if (!name) {
        return name.error();
    }
    const auto found = std::ranges::find(device->interfaces, name.value(), &InterfaceConfig::name);
    if (found == device->interfaces.end()) {
        Result<JsonValue> name_value = field(object.value(), InterfaceKey);
        const std::string message = "device " + std::to_string(id.value()) +
                                    " has no interface named \"" + name.value() + "\"";
        return name_value ? error_at(name_value.value(), message) : name_value.error();
    }
    const auto index = static_cast<std::uint32_t>(found - device->interfaces.begin());
    return LinkEndpoint{.device = device->id, .interface_index = index};
}

Result<LinkSpeed> read_speed(const JsonValue& link) {
    Result<JsonValue> value = field(link, SpeedKey);
    if (!value) {
        return value.error();
    }
    Result<std::int64_t> mbps = convert(engine::data::json_as_integer(value.value()));
    if (!mbps) {
        return mbps.error();
    }
    constexpr std::array<LinkSpeed, 3> Speeds = {
        LinkSpeed::Mbps10,
        LinkSpeed::Mbps100,
        LinkSpeed::Mbps1000,
    };
    for (const LinkSpeed speed : Speeds) {
        if (mbps.value() == static_cast<std::int64_t>(speed)) {
            return speed;
        }
    }
    const std::string message =
        std::to_string(mbps.value()) + " is not a supported speed (10, 100 or 1000)";
    return error_at(value.value(), message);
}

Result<LinkConfig> read_link(const JsonValue& object, const Document& doc) {
    constexpr std::array<std::string_view, 6> Fields = {
        IdKey, EndAKey, EndBKey, SpeedKey, DelayKey, QueueKey,
    };
    if (const Result<void> checked = check_fields(object, Fields); !checked) {
        return checked.error();
    }
    LinkConfig link;
    Result<std::uint32_t> id = id_field(object, IdKey);
    if (!id) {
        return id.error();
    }
    link.id = LinkId{id.value()};
    Result<LinkEndpoint> a = read_end(object, EndAKey, doc);
    if (!a) {
        return a.error();
    }
    link.a = a.value();
    Result<LinkEndpoint> b = read_end(object, EndBKey, doc);
    if (!b) {
        return b.error();
    }
    link.b = b.value();
    Result<LinkSpeed> speed = read_speed(object);
    if (!speed) {
        return speed.error();
    }
    link.speed = speed.value();
    Result<std::int64_t> delay =
        integer_field(object, DelayKey, 0, static_cast<std::int64_t>(MaxPropagationDelay));
    if (!delay) {
        return delay.error();
    }
    link.propagation_delay = static_cast<SimTime>(delay.value());
    Result<std::int64_t> queue =
        integer_field(object, QueueKey, 0, std::numeric_limits<std::uint32_t>::max());
    if (!queue) {
        return queue.error();
    }
    link.queue_capacity = static_cast<std::uint32_t>(queue.value());
    return link;
}

// Reads the "links" list into doc, after the devices. Ids must be unique.
Result<void> read_links(const JsonValue& root, Document& doc) {
    Result<JsonValue> list = field(root, LinksKey);
    if (!list) {
        return list.error();
    }
    Result<std::size_t> count = convert(engine::data::json_array_size(list.value()));
    if (!count) {
        return count.error();
    }
    for (std::size_t i = 0; i < count.value(); ++i) {
        Result<JsonValue> element = convert(engine::data::json_element(list.value(), i));
        if (!element) {
            return element.error();
        }
        Result<LinkConfig> link = read_link(element.value(), doc);
        if (!link) {
            return link.error();
        }
        if (find_link(doc, link.value().id) != nullptr) {
            Result<JsonValue> id_value = field(element.value(), IdKey);
            const std::string message =
                "another link already has the id " + std::to_string(link.value().id.value);
            return id_value ? error_at(id_value.value(), message) : id_value.error();
        }
        doc.network.links.push_back(link.value());
    }
    return ok();
}

// The next ids must be larger than every id in use, or the next device or link
// would take an id that already exists.
Result<void> check_next_ids(const JsonValue& root, const Document& doc) {
    std::uint32_t largest_device = 0;
    for (const DeviceConfig& device : doc.network.devices) {
        largest_device = std::max(largest_device, device.id.value);
    }
    if (doc.next_device_id.value <= largest_device) {
        Result<JsonValue> value = field(root, NextDeviceIdKey);
        const std::string message = "must be larger than every device id (the largest is " +
                                    std::to_string(largest_device) + ")";
        return value ? error_at(value.value(), message) : value.error();
    }
    std::uint32_t largest_link = 0;
    for (const LinkConfig& link : doc.network.links) {
        largest_link = std::max(largest_link, link.id.value);
    }
    if (doc.next_link_id.value <= largest_link) {
        Result<JsonValue> value = field(root, NextLinkIdKey);
        const std::string message = "must be larger than every link id (the largest is " +
                                    std::to_string(largest_link) + ")";
        return value ? error_at(value.value(), message) : value.error();
    }
    return ok();
}

Result<Document> read_document(const JsonValue& root) {
    // The version first: a file of another version may have other fields, and
    // "version 2 is not supported" says more than "unknown field".
    Result<JsonValue> version = field(root, FormatVersionKey);
    if (!version) {
        return version.error();
    }
    Result<std::int64_t> number = convert(engine::data::json_as_integer(version.value()));
    if (!number) {
        return number.error();
    }
    if (number.value() != DesignFormatVersion) {
        const std::string message = "version " + std::to_string(number.value()) +
                                    " is not supported (this program reads version " +
                                    std::to_string(DesignFormatVersion) + ")";
        return error_at(version.value(), message);
    }

    constexpr std::array<std::string_view, 5> Fields = {
        FormatVersionKey, NextDeviceIdKey, NextLinkIdKey, DevicesKey, LinksKey,
    };
    if (const Result<void> checked = check_fields(root, Fields); !checked) {
        return checked.error();
    }

    Document doc;
    Result<std::uint32_t> next_device = id_field(root, NextDeviceIdKey);
    if (!next_device) {
        return next_device.error();
    }
    doc.next_device_id = DeviceId{next_device.value()};
    Result<std::uint32_t> next_link = id_field(root, NextLinkIdKey);
    if (!next_link) {
        return next_link.error();
    }
    doc.next_link_id = LinkId{next_link.value()};

    if (const Result<void> devices = read_devices(root, doc); !devices) {
        return devices.error();
    }
    if (const Result<void> links = read_links(root, doc); !links) {
        return links.error();
    }
    if (const Result<void> ids = check_next_ids(root, doc); !ids) {
        return ids.error();
    }
    return doc;
}

// Every reason a document cannot be written starts the same way, so the
// editor can show it as is.
Error cannot_save(std::string_view reason) {
    return Error{"cannot save: " + std::string{reason}};
}

} // namespace

Result<std::string> document_to_json(const Document& doc) {
    engine::data::JsonBuilder builder = engine::data::create_json_builder();
    const JsonObjectBuilder root = engine::data::json_builder_root(builder);
    engine::data::json_set_integer(root, FormatVersionKey, DesignFormatVersion);
    engine::data::json_set_integer(root, NextDeviceIdKey, doc.next_device_id.value);
    engine::data::json_set_integer(root, NextLinkIdKey, doc.next_link_id.value);

    const JsonArrayBuilder devices = engine::data::json_add_array(root, DevicesKey);
    for (const DeviceConfig& device : doc.network.devices) {
        if (const Result<void> written = write_device(devices, doc, device); !written) {
            return cannot_save(written.error().message);
        }
    }
    const JsonArrayBuilder links = engine::data::json_add_array(root, LinksKey);
    for (const LinkConfig& link : doc.network.links) {
        if (const Result<void> written = write_link(links, doc, link); !written) {
            return cannot_save(written.error().message);
        }
    }
    Result<std::string> text = convert(engine::data::write_json(builder));
    if (!text) {
        return cannot_save(text.error().message);
    }

    // A file that cannot be opened again is worse than no file. The operations
    // in document.hpp never build such a document, but one put together by
    // hand could (two devices with one id, a prefix length of 40, ...): read
    // the text back and refuse it unless it gives the same document.
    Result<Document> again = document_from_json(text.value(), "the document");
    if (!again) {
        return cannot_save(again.error().message);
    }
    if (again.value() != doc) {
        return cannot_save("the document does not read back the same");
    }
    return text;
}

Result<Document> document_from_json(std::string_view text, std::string_view source_name) {
    Result<engine::data::JsonDocument> json = convert(engine::data::parse_json(text, source_name));
    if (!json) {
        return json.error();
    }
    return read_document(engine::data::json_root(json.value()));
}

} // namespace netsim::design
