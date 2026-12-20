#pragma once

// What the Properties and Problems panels need, with no ImGui, so
// designer_tests can check it without a window (#30).
//
// Editing a setting as text. The Properties panel shows each setting in a
// text field. What the user types stays in the field, and only there, until
// Enter or a click elsewhere "commits" it: only then is it read (parsed) and,
// if it is valid, turned into a document operation. An invalid text never
// reaches the document; the field keeps it, turns red, and shows why.
//
//     PropertiesState state;
//     begin_edit(state, doc, key);        // the field got the keyboard
//     state.edit->text = "192.168.1.300/24";
//     commit_edit(state, doc);            // fails: the field keeps the text
//                                         // and state.edit->error says why
//
// The text being typed belongs to the interface, not to the document: it is
// not a setting until it is valid. So it lives here, in PropertiesState, keyed
// by the item (device or link) and the field it was typed into. When the
// selection changes, the half-typed text is thrown away, so it can never be
// applied to another device than the one it was typed for.

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "canvas_view.hpp"

namespace netsim::designer {

// The settings shown as text fields. The link's speed is picked from a list,
// so it is not here.
enum class Field : std::uint8_t {
    Name,          // a device's name
    Address,       // the address and prefix of one interface (FieldKey::index)
    Gateway,       // a device's default gateway
    Delay,         // a link's propagation delay
    QueueCapacity, // a link's queue capacity
    PortCount,     // how many ports a switch has, or interfaces a router has
    // A router's static route: FieldKey::index is its row. The row after the
    // last route is the one being added (RouteDraft).
    RouteDestination,
    RouteNextHop,
};

// One field of one item: what the text being typed belongs to.
struct FieldKey {
    Item item;
    Field field = Field::Name;
    std::uint32_t index = 0; // which interface (Address) or route (Route...)
    friend constexpr bool operator==(const FieldKey&, const FieldKey&) = default;
};

// The field being edited, and what is in it.
struct FieldEdit {
    FieldKey key;
    std::string text;     // what the user typed
    std::string error;    // why the last commit failed; empty before one did
    std::string original; // what the field showed when the edit began
};

// A route being added. A route needs both its destination and its next hop, so
// until both can be read they are only here, not in the document.
struct RouteDraft {
    DeviceId router;
    std::string destination;
    std::string next_hop;
};

struct PropertiesState {
    // Empty when no field holds text of its own: every field then shows the
    // document's value.
    std::optional<FieldEdit> edit;
    // Set while the router's route list has a new row.
    std::optional<RouteDraft> draft = std::nullopt;
};

// The document's value of a field, as the field shows it: "192.168.1.10/24",
// "500 ns", "" for an address that is not set. Empty when the item is gone.
[[nodiscard]] std::string field_text(const design::Document& doc, const FieldKey& key);

// What the field shows when nobody is typing in it: the document's value, or,
// for the row of a route being added, what was typed there before.
[[nodiscard]] std::string shown_text(const PropertiesState& state, const design::Document& doc,
                                     const FieldKey& key);

// The field got the keyboard. Starts editing it with the document's value,
// unless it is already being edited: then the text typed before, rejected or
// not, stays, so a mistake can be fixed instead of typed again.
void begin_edit(PropertiesState& state, const design::Document& doc, const FieldKey& key);

// Reads the text being edited and applies it to the document. On success the
// edit ends and the field shows the document's value again. On failure the
// document is unchanged, and the edit stays, with the reason in its error.
// Does nothing (and succeeds) when no field is being edited.
Result<void> commit_edit(PropertiesState& state, design::Document& doc);

// Commits the text typed in another field than `key`, when that field has not
// done it yet: `key` is about to be edited. Text already refused, or not
// changed, is left alone.
Result<void> commit_left_behind(PropertiesState& state, design::Document& doc, const FieldKey& key);

// Ends the edit without applying it (Escape).
void cancel_edit(PropertiesState& state);

// Throws away an edit, and a route being added, that belong to another item
// than the one selected.
void follow_selection(PropertiesState& state, const Item& selection);

// Throws away an edit whose field no longer shows what it did when the edit
// began: an undo or a removed route changed what the text was typed over.
void drop_stale_edit(PropertiesState& state, const design::Document& doc);

// Adds an empty row to the router's route list (a RouteDraft).
void begin_route(PropertiesState& state, DeviceId router);

// Removes the route at index, as one step. An index past the last route is the
// row being added: it is just thrown away.
Result<void> remove_route_row(PropertiesState& state, design::Document& doc, DeviceId router,
                              std::size_t index);

// Reads the text typed into a field and applies it with the matching
// document operation. An empty address or gateway means "none".
Result<void> apply_field(design::Document& doc, const FieldKey& key, std::string_view text);

// --- Durations ----------------------------------------------------------------

// A duration typed by a person: a whole number, then optionally a unit, "ns"
// (the default), "us" or "ms" or "s", with or without a space: "500", "5 us",
// "2ms". Fails on anything else, or when the value does not fit in a SimTime.
[[nodiscard]] Result<SimTime> parse_duration(std::string_view text);

// A duration in the largest unit that shows it exactly: "500 ns", "5 us",
// "1 ms", "2 s", "1500 ns".
[[nodiscard]] std::string format_duration(SimTime duration);

// --- Problems -----------------------------------------------------------------

// The problems validate() finds in the document, computed again only when the
// network changes, not on every frame. Comparing two networks member by member
// is much cheaper than validating one, and it cannot forget a change the way a
// "something changed" flag set by hand could.
struct ProblemList {
    std::optional<NetworkConfig> checked; // the network the problems are about
    std::vector<Problem> problems;
    std::uint64_t validations = 0; // how many times validate() ran, for tests
};

// Validates the network if it differs from the one checked last. Returns true
// when it did.
bool refresh_problems(ProblemList& list, const NetworkConfig& network);

// The item a problem is about: its device or its link.
[[nodiscard]] Item problem_item(const Problem& problem);

// The problems about one item, in the order validate() gives them.
[[nodiscard]] std::vector<Problem> problems_of(std::span<const Problem> problems, const Item& item);

} // namespace netsim::designer
