#include "cable_tool.hpp"

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace netsim::designer {

namespace {

CableOutcome failed(CableDraft& draft, std::string error) {
    cancel_cable(draft);
    return CableOutcome{.step = CableStep::Failed, .link = LinkId{}, .error = std::move(error)};
}

CableOutcome waiting() {
    return CableOutcome{.step = CableStep::Waiting, .link = LinkId{}, .error = {}};
}

CableOutcome choosing() {
    return CableOutcome{.step = CableStep::ChoosingPort, .link = LinkId{}, .error = {}};
}

// Both ends are known: make the cable, and start over whatever happens.
CableOutcome finish(design::Document& doc, CableDraft& draft, LinkEndpoint end) {
    const LinkEndpoint start = draft.start.value_or(LinkEndpoint{});
    cancel_cable(draft);
    const Result<LinkId> link = design::connect(doc, start, end);
    CableOutcome outcome;
    if (!link) {
        outcome.step = CableStep::Failed;
        outcome.error = link.error().message;
        return outcome;
    }
    outcome.step = CableStep::Connected;
    outcome.link = link.value();
    return outcome;
}

// The interface chosen for one end (from a click on a device with one free
// interface, or from the menu): it becomes the start, or it ends the cable.
CableOutcome use_interface(design::Document& doc, CableDraft& draft, LinkEndpoint end) {
    draft.menu.reset();
    if (!draft.start.has_value()) {
        draft.start = end;
        return waiting();
    }
    return finish(doc, draft, end);
}

} // namespace

bool is_drafting(const CableDraft& draft) {
    return draft.start.has_value() || draft.menu.has_value();
}

std::optional<DeviceId> draft_device(const CableDraft& draft) {
    if (draft.start.has_value()) {
        return draft.start->device;
    }
    if (draft.menu.has_value()) {
        return draft.menu->device;
    }
    return std::nullopt;
}

std::vector<std::uint32_t> free_interfaces(const design::Document& doc, DeviceId device) {
    std::vector<std::uint32_t> free;
    const DeviceConfig* config = design::find_device(doc, device);
    if (config == nullptr) {
        return free;
    }
    for (std::uint32_t i = 0; i < config->interfaces.size(); ++i) {
        if (design::link_at(doc, device, i) == nullptr) {
            free.push_back(i);
        }
    }
    return free;
}

CableOutcome click_device(design::Document& doc, CableDraft& draft, DeviceId device) {
    const DeviceConfig* config = design::find_device(doc, device);
    if (config == nullptr) {
        return failed(draft, "cannot connect device " + std::to_string(device.value) +
                                 ": it does not exist");
    }
    if (draft.start.has_value() && (draft.start->device == device)) {
        return failed(draft, "cannot connect \"" + config->name +
                                 "\" to itself; click a different device");
    }
    std::vector<std::uint32_t> free = free_interfaces(doc, device);
    if (free.empty()) {
        return failed(draft, design::no_free_interface_message(*config));
    }
    if (free.size() == 1) {
        return use_interface(doc, draft, LinkEndpoint{device, free.front()});
    }
    draft.menu = PortMenu{.device = device, .free = std::move(free)};
    return choosing();
}

CableOutcome choose_port(design::Document& doc, CableDraft& draft, std::uint32_t interface_index) {
    if (!draft.menu.has_value()) {
        return failed(draft, "no port menu is open");
    }
    const PortMenu& menu = *draft.menu;
    if (std::ranges::find(menu.free, interface_index) == menu.free.end()) {
        return failed(draft, "that interface is not free");
    }
    return use_interface(doc, draft, LinkEndpoint{menu.device, interface_index});
}

void cancel_cable(CableDraft& draft) {
    draft = CableDraft{};
}

} // namespace netsim::designer
