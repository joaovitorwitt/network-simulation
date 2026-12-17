#pragma once

// The Cable tool's steps, with no ImGui, so designer_tests can check which
// interface each end of a cable ends up on (#71).
//
// A cable is made with two clicks, one per device. A host has one interface,
// so a click on it says everything. A switch has many: when the clicked
// device has more than one free interface, a small menu lists them, the first
// free one on top, and the cable end waits for the choice:
//
//     CableDraft draft;
//     click_device(doc, draft, pc1);      // Waiting: the cable starts at PC-1 eth0
//     click_device(doc, draft, sw);       // ChoosingPort: draft.menu lists port1..port8
//     choose_port(doc, draft, 2);         // Connected: PC-1 eth0 <-> SW-1 port3
//
// Escape, a click on empty space or a change of tool throws the draft away
// (cancel_cable).

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace netsim::designer {

// The menu of free interfaces of one device.
struct PortMenu {
    DeviceId device;
    std::vector<std::uint32_t> free; // ascending: the first free one on top
    friend bool operator==(const PortMenu&, const PortMenu&) = default;
};

// A cable being made.
struct CableDraft {
    // The first end, once it is known (device and interface).
    std::optional<LinkEndpoint> start;
    // The menu that is open, for the first end (when start is empty) or for
    // the second.
    std::optional<PortMenu> menu;
    friend bool operator==(const CableDraft&, const CableDraft&) = default;
};

enum class CableStep : std::uint8_t {
    Waiting,      // the first end is known: click the second device
    ChoosingPort, // a menu is open: choose an interface
    Connected,    // the cable was made (link)
    Failed,       // nothing was made (error says why); the draft is empty again
};

struct CableOutcome {
    CableStep step = CableStep::Waiting;
    LinkId link{};      // when Connected
    std::string error;  // when Failed
};

// True while a cable is being made: an end is known or a menu is open.
[[nodiscard]] bool is_drafting(const CableDraft& draft);

// The device the cable starts from, or the one whose menu is open for the
// first end. Empty when no cable is being made.
[[nodiscard]] std::optional<DeviceId> draft_device(const CableDraft& draft);

// The interfaces of a device that have no cable, ascending. Empty when the
// device does not exist.
[[nodiscard]] std::vector<std::uint32_t> free_interfaces(const design::Document& doc,
                                                         DeviceId device);

// A click on a device with the Cable tool. Fails, with the same messages as
// design::connect, when the device has no free interface or is the one the
// cable starts from. A click while a menu is open replaces the menu.
CableOutcome click_device(design::Document& doc, CableDraft& draft, DeviceId device);

// An interface chosen in the open menu. Fails when no menu is open or the
// interface is not in it.
CableOutcome choose_port(design::Document& doc, CableDraft& draft, std::uint32_t interface_index);

// Throws the cable being made away.
void cancel_cable(CableDraft& draft);

} // namespace netsim::designer
