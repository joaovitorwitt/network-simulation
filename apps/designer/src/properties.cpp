#include "properties.hpp"

#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "canvas_view.hpp"

namespace netsim::designer {

namespace {

// The units a duration may be typed in, from the largest.
struct DurationUnit {
    std::string_view name;
    SimTime size;
};
constexpr std::array<DurationUnit, 4> DurationUnits{
    DurationUnit{.name = "s", .size = Second},
    DurationUnit{.name = "ms", .size = Millisecond},
    DurationUnit{.name = "us", .size = Microsecond},
    DurationUnit{.name = "ns", .size = Nanosecond},
};

// The text without the spaces around it: " 10.0.0.1 " is meant as "10.0.0.1".
std::string_view trim(std::string_view text) {
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    return text;
}

// The digits at the start of text, as a number; text is left after them.
// Empty when there is no digit or the number does not fit in 64 bits.
std::optional<std::uint64_t> read_number(std::string_view& text) {
    const char* const first = text.data();
    const char* const last = first + text.size();
    std::uint64_t value = 0;
    const std::from_chars_result read = std::from_chars(first, last, value);
    if (read.ec != std::errc{}) {
        return std::nullopt;
    }
    text.remove_prefix(static_cast<std::size_t>(read.ptr - first));
    return value;
}

Error duration_error(std::string_view text, std::string_view reason) {
    std::string message = "invalid duration \"";
    message += text;
    message += "\": ";
    message += reason;
    return Error{std::move(message)};
}

Result<std::uint32_t> parse_queue_capacity(std::string_view text) {
    std::string_view rest = text;
    const std::optional<std::uint64_t> value = read_number(rest);
    if (!value.has_value() || !rest.empty() || *value > std::numeric_limits<std::uint32_t>::max()) {
        std::string message = "invalid queue capacity \"";
        message += text;
        message += "\": type a whole number of frames, from 0 to 4294967295";
        return Error{std::move(message)};
    }
    return static_cast<std::uint32_t>(*value);
}

// A switch's port count or a router's interface count: a whole number. Whether
// it is in range, and whether the ones that would go are free, is for
// set_interface_count to say.
Result<std::uint32_t> parse_interface_count(std::string_view text, DeviceKind kind) {
    std::string_view rest = text;
    const std::optional<std::uint64_t> value = read_number(rest);
    if (!value.has_value() || !rest.empty() || *value > std::numeric_limits<std::uint32_t>::max()) {
        const bool router = (kind == DeviceKind::Router);
        std::string message = router ? "invalid interface count \"" : "invalid port count \"";
        message += text;
        message += router ? "\": type a whole number of interfaces, such as 2"
                          : "\": type a whole number of ports, such as 8";
        return Error{std::move(message)};
    }
    return static_cast<std::uint32_t>(*value);
}

// The router's route at row index, or nullptr when there is none.
const RouteConfig* find_route(const design::Document& doc, DeviceId router, std::size_t index) {
    const DeviceConfig* device = design::find_device(doc, router);
    if ((device == nullptr) || (index >= device->routes.size())) {
        return nullptr;
    }
    return &device->routes[index];
}

bool is_route_field(Field field) {
    return (field == Field::RouteDestination) || (field == Field::RouteNextHop);
}

// Whether key is a field of the row being added.
bool is_draft_field(const PropertiesState& state, const design::Document& doc,
                    const FieldKey& key) {
    if (!state.draft.has_value() || !is_route_field(key.field) ||
        !(key.item == device_item(state.draft->router))) {
        return false;
    }
    const DeviceConfig* device = design::find_device(doc, state.draft->router);
    return (device != nullptr) && (key.index == device->routes.size());
}

// One field of a route the router has: the other one stays as it is.
Result<void> apply_route_field(design::Document& doc, DeviceId router, const FieldKey& key,
                               std::string_view text) {
    const RouteConfig* route = find_route(doc, router, key.index);
    // Without a route, set_route says why before it reads the texts.
    std::string destination = (route != nullptr) ? to_string(route->destination) : std::string{};
    std::string next_hop = (route != nullptr) ? to_string(route->next_hop) : std::string{};
    (key.field == Field::RouteDestination ? destination : next_hop) = trim(text);
    return design::set_route(doc, router, key.index, destination, next_hop);
}

// One field of the row being added. Each is checked as it is typed, with the
// message design::add_route would give; the route is added once both are there.
Result<void> apply_draft_field(PropertiesState& state, design::Document& doc, Field field,
                               std::string_view text) {
    if (!state.draft.has_value()) {
        return ok();
    }
    RouteDraft& draft = *state.draft;
    const std::string_view trimmed = trim(text);
    if (!trimmed.empty()) {
        if (field == Field::RouteDestination) {
            if (const Result<Ipv4Prefix> prefix = parse_ipv4_prefix(trimmed); !prefix) {
                return prefix.error();
            }
        } else if (const Result<Ipv4Address> address = parse_ipv4_address(trimmed); !address) {
            return address.error();
        }
    }
    (field == Field::RouteDestination ? draft.destination : draft.next_hop) = trimmed;
    if (draft.destination.empty() || draft.next_hop.empty()) {
        return ok();
    }
    Result<void> added = design::add_route(doc, draft.router, draft.destination, draft.next_hop);
    if (added) {
        state.draft.reset();
    }
    return added;
}

Result<void> apply_device_field(design::Document& doc, DeviceId device, const FieldKey& key,
                                std::string_view text) {
    switch (key.field) {
        case Field::Name:
            return design::rename_device(doc, device, std::string{text});
        case Field::Address: {
            const std::string_view trimmed = trim(text);
            if (trimmed.empty()) {
                return design::set_interface_ipv4(doc, device, key.index, std::nullopt);
            }
            const Result<Ipv4Prefix> prefix = parse_ipv4_prefix(trimmed);
            if (!prefix) {
                return prefix.error();
            }
            return design::set_interface_ipv4(doc, device, key.index, prefix.value());
        }
        case Field::Gateway: {
            const std::string_view trimmed = trim(text);
            if (trimmed.empty()) {
                return design::set_default_gateway(doc, device, std::nullopt);
            }
            const Result<Ipv4Address> address = parse_ipv4_address(trimmed);
            if (!address) {
                return address.error();
            }
            return design::set_default_gateway(doc, device, address.value());
        }
        case Field::PortCount: {
            const DeviceConfig* config = design::find_device(doc, device);
            const DeviceKind kind = (config != nullptr) ? config->kind : DeviceKind::Switch;
            const Result<std::uint32_t> count = parse_interface_count(trim(text), kind);
            if (!count) {
                return count.error();
            }
            return design::set_interface_count(doc, device, count.value());
        }
        case Field::RouteDestination:
        case Field::RouteNextHop:
            return apply_route_field(doc, device, key, text);
        case Field::Delay:
        case Field::QueueCapacity:
            break;
    }
    return Error{"this setting belongs to a link, not to a device"};
}

Result<void> apply_link_field(design::Document& doc, LinkId link, Field field,
                              std::string_view text) {
    switch (field) {
        case Field::Delay: {
            const Result<SimTime> delay = parse_duration(trim(text));
            if (!delay) {
                return delay.error();
            }
            return design::set_propagation_delay(doc, link, delay.value());
        }
        case Field::QueueCapacity: {
            const Result<std::uint32_t> capacity = parse_queue_capacity(trim(text));
            if (!capacity) {
                return capacity.error();
            }
            return design::set_queue_capacity(doc, link, capacity.value());
        }
        case Field::Name:
        case Field::Address:
        case Field::Gateway:
        case Field::PortCount:
        case Field::RouteDestination:
        case Field::RouteNextHop:
            break;
    }
    return Error{"this setting belongs to a device, not to a link"};
}

std::string device_field_text(const DeviceConfig& device, const FieldKey& key) {
    switch (key.field) {
        case Field::Name:
            return device.name;
        case Field::Address:
            if (key.index >= device.interfaces.size()) {
                return {};
            }
            if (const std::optional<Ipv4Prefix>& ipv4 = device.interfaces[key.index].ipv4) {
                return to_string(*ipv4);
            }
            return {};
        case Field::Gateway:
            return device.default_gateway.has_value() ? to_string(*device.default_gateway)
                                                      : std::string{};
        case Field::PortCount:
            return std::to_string(device.interfaces.size());
        case Field::RouteDestination:
            return (key.index < device.routes.size())
                       ? to_string(device.routes[key.index].destination)
                       : std::string{};
        case Field::RouteNextHop:
            return (key.index < device.routes.size()) ? to_string(device.routes[key.index].next_hop)
                                                      : std::string{};
        case Field::Delay:
        case Field::QueueCapacity:
            break;
    }
    return {};
}

std::string link_field_text(const LinkConfig& link, Field field) {
    switch (field) {
        case Field::Delay:
            return format_duration(link.propagation_delay);
        case Field::QueueCapacity:
            return std::to_string(link.queue_capacity);
        case Field::Name:
        case Field::Address:
        case Field::Gateway:
        case Field::PortCount:
        case Field::RouteDestination:
        case Field::RouteNextHop:
            break;
    }
    return {};
}

} // namespace

std::string field_text(const design::Document& doc, const FieldKey& key) {
    switch (key.item.kind) {
        case ItemKind::Device: {
            const DeviceConfig* device = design::find_device(doc, key.item.device);
            return (device != nullptr) ? device_field_text(*device, key) : std::string{};
        }
        case ItemKind::Link: {
            const LinkConfig* link = design::find_link(doc, key.item.link);
            return (link != nullptr) ? link_field_text(*link, key.field) : std::string{};
        }
        case ItemKind::None:
            break;
    }
    return {};
}

std::string shown_text(const PropertiesState& state, const design::Document& doc,
                       const FieldKey& key) {
    if (state.draft.has_value() && is_draft_field(state, doc, key)) {
        return (key.field == Field::RouteDestination) ? state.draft->destination
                                                      : state.draft->next_hop;
    }
    return field_text(doc, key);
}

void begin_edit(PropertiesState& state, const design::Document& doc, const FieldKey& key) {
    if (state.edit.has_value() && state.edit->key == key) {
        return;
    }
    const std::string shown = shown_text(state, doc, key);
    state.edit = FieldEdit{.key = key, .text = shown, .error = {}, .original = shown};
}

Result<void> commit_edit(PropertiesState& state, design::Document& doc) {
    if (!state.edit.has_value()) {
        return ok();
    }
    const FieldKey key = state.edit->key;
    Result<void> applied = is_draft_field(state, doc, key)
                               ? apply_draft_field(state, doc, key.field, state.edit->text)
                               : apply_field(doc, key, state.edit->text);
    if (!applied) {
        state.edit->error = applied.error().message;
        return applied;
    }
    state.edit.reset();
    return ok();
}

Result<void> commit_left_behind(PropertiesState& state, design::Document& doc,
                                const FieldKey& key) {
    if (!state.edit.has_value() || (state.edit->key == key) || !state.edit->error.empty() ||
        (state.edit->text == state.edit->original)) {
        return ok();
    }
    return commit_edit(state, doc);
}

void cancel_edit(PropertiesState& state) {
    state.edit.reset();
}

void follow_selection(PropertiesState& state, const Item& selection) {
    if (state.edit.has_value() && !(state.edit->key.item == selection)) {
        state.edit.reset();
    }
    if (state.draft.has_value() && !(device_item(state.draft->router) == selection)) {
        state.draft.reset();
    }
}

void drop_stale_edit(PropertiesState& state, const design::Document& doc) {
    if (state.edit.has_value() &&
        (shown_text(state, doc, state.edit->key) != state.edit->original)) {
        state.edit.reset();
    }
}

void begin_route(PropertiesState& state, DeviceId router) {
    state.draft = RouteDraft{.router = router, .destination = {}, .next_hop = {}};
}

Result<void> remove_route_row(PropertiesState& state, design::Document& doc, DeviceId router,
                              std::size_t index) {
    // The rows after this one move up, so typed text no longer belongs to its row.
    cancel_edit(state);
    const DeviceConfig* device = design::find_device(doc, router);
    if ((device != nullptr) && (index >= device->routes.size()) && state.draft.has_value()) {
        state.draft.reset();
        return ok();
    }
    return design::remove_route(doc, router, index);
}

Result<void> apply_field(design::Document& doc, const FieldKey& key, std::string_view text) {
    switch (key.item.kind) {
        case ItemKind::Device:
            return apply_device_field(doc, key.item.device, key, text);
        case ItemKind::Link:
            return apply_link_field(doc, key.item.link, key.field, text);
        case ItemKind::None:
            break;
    }
    return Error{"nothing is selected"};
}

Result<SimTime> parse_duration(std::string_view text) {
    std::string_view rest = text;
    const std::optional<std::uint64_t> value = read_number(rest);
    if (!value.has_value()) {
        return duration_error(text, "start with a whole number, such as 500 ns or 5 us");
    }
    rest = trim(rest);
    SimTime unit = Nanosecond;
    if (!rest.empty()) {
        bool known = false;
        for (const DurationUnit& candidate : DurationUnits) {
            if (rest == candidate.name) {
                unit = candidate.size;
                known = true;
            }
        }
        if (!known) {
            return duration_error(text, "the unit must be ns, us, ms or s");
        }
    }
    if (*value > std::numeric_limits<SimTime>::max() / unit) {
        return duration_error(text, "it is too long");
    }
    return *value * unit;
}

std::string format_duration(SimTime duration) {
    for (const DurationUnit& unit : DurationUnits) {
        if (duration >= unit.size && duration % unit.size == 0) {
            std::string text = std::to_string(duration / unit.size);
            text += ' ';
            text += unit.name;
            return text;
        }
    }
    return "0 ns";
}

bool refresh_problems(ProblemList& list, const NetworkConfig& network) {
    if (list.checked.has_value() && *list.checked == network) {
        return false;
    }
    list.problems = validate(network);
    list.checked = network;
    ++list.validations;
    return true;
}

Item problem_item(const Problem& problem) {
    if (problem.device.has_value()) {
        return device_item(*problem.device);
    }
    if (problem.link.has_value()) {
        return link_item(*problem.link);
    }
    return Item{};
}

std::vector<Problem> problems_of(std::span<const Problem> problems, const Item& item) {
    std::vector<Problem> found;
    for (const Problem& problem : problems) {
        if (problem_item(problem) == item) {
            found.push_back(problem);
        }
    }
    return found;
}

} // namespace netsim::designer
