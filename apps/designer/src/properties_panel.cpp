#include "properties_panel.hpp"

#include <netsim/design/document.hpp>
#include <netsim/host.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>
#include <netsim/switch.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "canvas_panel.hpp"
#include "canvas_view.hpp"
#include "frames_panel.hpp"
#include "live_tables.hpp"
#include "properties.hpp"
#include "queues.hpp"
#include "run_session.hpp"
#include "text_input.hpp"

namespace netsim::designer {

namespace {

constexpr ImVec4 ErrorColor{1.0f, 0.45f, 0.40f, 1.0f};
constexpr ImVec4 WarningColor{0.95f, 0.80f, 0.35f, 1.0f};
constexpr ImVec4 GoodColor{0.45f, 0.85f, 0.50f, 1.0f};
// The background of a field whose text was refused.
constexpr ImVec4 ErrorFieldColor{0.45f, 0.12f, 0.12f, 1.0f};

// A new or changed row of a live table, at full strength (it fades out).
constexpr ImVec4 HighlightColor{0.95f, 0.80f, 0.35f, 0.40f};
// "Flooded", in the color the diagram gives flooded frames.
constexpr ImVec4 FloodedColor{1.00f, 0.62f, 0.30f, 1.0f};
// A queue that dropped frames, in the red of the drop marks on the diagram.
constexpr ImVec4 DroppedColor{1.00f, 0.42f, 0.38f, 1.0f};

// Labels are this many font heights wide, so the fields line up.
constexpr float LabelWidthInFonts = 5.0f;

// Rows shown before a table scrolls: tall enough for a small network, short
// enough to leave room for what comes below.
constexpr std::size_t MaxTableRows = 8;
constexpr std::size_t MaxDecisionRows = 6;

void set_status(StatusMessage& status, std::string text) {
    status = StatusMessage{.text = std::move(text), .is_error = false};
}

void set_error(StatusMessage& status, std::string text) {
    status = StatusMessage{.text = std::move(text), .is_error = true};
}

// A label on the left of a row; the field or value follows on the same line.
void row_label(const char* label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetFontSize() * LabelWidthInFonts);
}

// A row with a value that cannot be edited.
void value_row(const char* label, const std::string& value) {
    row_label(label);
    ImGui::TextUnformatted(value.empty() ? "none" : value.c_str());
}

// One text field without a label, as wide as what is left of its row or cell,
// edited as properties.hpp describes. ImGui is "immediate
// mode": nothing remembers the field between frames but us. Each frame we
// hand it the text to show, then ask what happened to it:
//
//     IsItemActivated     it just got the keyboard: start an edit
//     (every frame)       copy what ImGui has into the edit
//     IsItemDeactivated   Enter, Tab or a click elsewhere: commit the text
//                         (Escape also deactivates it: then cancel)
void field_input(const char* id, const char* name, const char* hint, const FieldKey& key,
                 design::Document& doc, PropertiesState& state, StatusMessage& status) {
    const bool own_text = state.edit.has_value() && state.edit->key == key;
    std::string text = own_text ? state.edit->text : shown_text(state, doc, key);
    const bool refused = own_text && !state.edit->error.empty();

    if (refused) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ErrorFieldColor);
        ImGui::PushStyleColor(ImGuiCol_Border, ErrorColor);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    }
    ImGui::SetNextItemWidth(-1.0f); // to the panel's right edge
    input_text(id, hint, text);
    if (refused) {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }

    if (ImGui::IsItemActivated()) {
        // A field higher up is drawn first: it takes over before the field
        // that lost the keyboard has committed what was typed there.
        if (const Result<void> left = commit_left_behind(state, doc, key); !left) {
            set_error(status, left.error().message);
        }
        begin_edit(state, doc, key);
    }
    if (state.edit.has_value() && state.edit->key == key) {
        state.edit->text = text;
    }
    if (ImGui::IsItemDeactivated()) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            cancel_edit(state);
        } else if (state.edit.has_value() && state.edit->key == key) {
            const std::string before = field_text(doc, key);
            if (const Result<void> committed = commit_edit(state, doc); !committed) {
                set_error(status, committed.error().message);
            } else if (field_text(doc, key) != before) {
                set_status(status, std::string{name} + " set");
            }
        }
    }
    // The reason, right under the field, while the field keeps the text.
    if (state.edit.has_value() && state.edit->key == key && !state.edit->error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ErrorColor);
        ImGui::TextWrapped("%s", state.edit->error.c_str());
        ImGui::PopStyleColor();
    }
}

// A labelled text field on its own row.
void text_field(const char* label, const char* hint, const FieldKey& key, design::Document& doc,
                PropertiesState& state, StatusMessage& status) {
    row_label(label);
    const std::string id = std::string{"##"} + label;
    field_input(id.c_str(), label, hint, key, doc, state, status);
}

// What validate() says about this item, under its settings.
void draw_item_problems(const ProblemList& problems, const Item& item) {
    const std::vector<Problem> found = problems_of(problems.problems, item);
    if (found.empty()) {
        return;
    }
    ImGui::Spacing();
    for (const Problem& problem : found) {
        const bool error = (problem.severity == Severity::Error);
        ImGui::PushStyleColor(ImGuiCol_Text, error ? ErrorColor : WarningColor);
        ImGui::TextWrapped("%s: %s", error ? "Error" : "Warning", problem.message.c_str());
        ImGui::PopStyleColor();
    }
}

// A table of the live tables (#72): a row per entry, a scroll bar past
// `max_rows` rows, and each column as wide as its text, with a horizontal
// scroll bar when the panel is narrower.
bool begin_live_table(const char* id, int columns, std::size_t rows, std::size_t max_rows) {
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX |
                                  ImGuiTableFlags_ScrollY;
    // NOLINTEND(bugprone-signed-bitwise)
    // With a scroll bar the table needs a height: the rows, the header and room
    // for the horizontal scroll bar.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float row_height = ImGui::GetTextLineHeight() + (2.0f * style.CellPadding.y);
    const auto shown = static_cast<float>(std::min(rows, max_rows) + 1);
    const ImVec2 size{0.0f, (shown * row_height) + style.ScrollbarSize + style.CellPadding.y};
    if (!ImGui::BeginTable(id, columns, flags, size)) {
        return false;
    }
    ImGui::TableSetupScrollFreeze(0, 1); // the header row stays visible
    return true;
}

// Paints the current row's background while it is highlighted (live_tables.hpp).
void highlight_row(float strength) {
    if (strength <= 0.0f) {
        return;
    }
    const ImVec4 color{HighlightColor.x, HighlightColor.y, HighlightColor.z,
                       HighlightColor.w * strength};
    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(color));
}

// Greyed text, wrapped at the panel's edge.
void hint(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void text_cell(const std::string& text) {
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(text.c_str());
}

// The host's ARP cache, as the run has it now (`ip neigh` on Linux).
void draw_arp_cache(const RunSession& run, const DeviceConfig& device, const LiveTables& tables) {
    ImGui::SeparatorText("ARP cache");
    const std::optional<std::span<const ArpEntry>> cache = arp_cache(run.simulation, device.id);
    const std::span<const ArpEntry> entries = cache.value_or(std::span<const ArpEntry>{});
    if (entries.empty()) {
        hint("Empty: no address learned yet, or every entry expired.");
        return;
    }
    if (!begin_live_table("arp", 5, entries.size(), MaxTableRows)) {
        return;
    }
    ImGui::TableSetupColumn("Address");
    ImGui::TableSetupColumn("MAC address");
    ImGui::TableSetupColumn("Interface");
    ImGui::TableSetupColumn("Confirmed (s ago)");
    ImGui::TableSetupColumn("Expires in (s)");
    ImGui::TableHeadersRow();
    const SimTime now = current_time(run.simulation);
    const auto marks = tables.marks.find(device.id);
    const std::vector<RowState> states = arp_row_states(entries);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const ArpEntryRow row = arp_entry_row(device, entries[i], now);
        ImGui::TableNextRow();
        if (marks != tables.marks.end()) {
            highlight_row(highlight(marks->second, states[i].key, tables.real_time));
        }
        text_cell(row.address);
        text_cell(row.mac);
        text_cell(row.interface);
        text_cell(row.age);
        text_cell(row.left);
    }
    ImGui::EndTable();
}

// The switch's MAC table, as the run has it now (`bridge fdb show` on Linux).
void draw_mac_table(const RunSession& run, const DeviceConfig& device, const LiveTables& tables) {
    ImGui::SeparatorText("MAC table");
    const std::vector<SwitchEntry> table =
        switch_table(run.simulation, device.id).value_or(std::vector<SwitchEntry>{});
    if (table.empty()) {
        hint("Empty: no frame has come in yet, or every entry expired.");
        return;
    }
    if (!begin_live_table("mac", 4, table.size(), MaxTableRows)) {
        return;
    }
    ImGui::TableSetupColumn("MAC address");
    ImGui::TableSetupColumn("Port");
    ImGui::TableSetupColumn("Seen (s ago)");
    ImGui::TableSetupColumn("Expires in (s)");
    ImGui::TableHeadersRow();
    const SimTime now = current_time(run.simulation);
    const auto marks = tables.marks.find(device.id);
    for (const SwitchEntry& entry : table) {
        const SwitchEntryRow row = switch_entry_row(device, entry, now);
        ImGui::TableNextRow();
        if (marks != tables.marks.end()) {
            // The row's key is its MAC address (switch_row_states).
            highlight_row(highlight(marks->second, row.mac, tables.real_time));
        }
        text_cell(row.mac);
        text_cell(row.port);
        text_cell(row.age);
        text_cell(row.left);
    }
    ImGui::EndTable();
}

// What the switch did with each frame, newest first. A click selects the
// frame in the Frames panel and keeps the decision's explanation below.
void draw_decisions(const RunSession& run, const DeviceConfig& device, LiveTables& tables,
                    FramesPanelState& frames) {
    ImGui::SeparatorText("Decisions");
    const auto found = tables.decisions.find(device.id);
    if (found == tables.decisions.end() || found->second.empty()) {
        hint("None yet: the switch has not handled a frame.");
        return;
    }
    const std::vector<std::size_t>& mine = found->second;
    const std::span<const SwitchDecision> decisions = switch_decisions(run.simulation);
    if (begin_live_table("decisions", 4, mine.size(), MaxDecisionRows)) {
        ImGui::TableSetupColumn("Time (s)");
        ImGui::TableSetupColumn("No.");
        ImGui::TableSetupColumn("Action");
        ImGui::TableSetupColumn("Ports");
        ImGui::TableHeadersRow();
        // Only the visible rows are built, so a storm's million decisions
        // cost no more than ten (as in the Frames panel).
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(mine.size()));
        while (clipper.Step()) {
            for (int shown = clipper.DisplayStart; shown < clipper.DisplayEnd; ++shown) {
                // Newest first: the first row is the last decision.
                const std::size_t index = mine[mine.size() - 1 - static_cast<std::size_t>(shown)];
                const SwitchDecision& decision = decisions[index];
                const DecisionRow row = decision_row(run.simulation.config, decision);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(index));
                if (ImGui::Selectable(row.time.c_str(), tables.selected_decision == index,
                                      ImGuiSelectableFlags_SpanAllColumns)) {
                    tables.selected_decision = index;
                    frames.show_frame = static_cast<std::size_t>(decision.transmission);
                }
                ImGui::PopID();
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", row.explanation.c_str());
                }
                text_cell(row.frame);
                ImGui::TableNextColumn();
                if (decision.action == SwitchAction::Flooded) {
                    ImGui::TextColored(FloodedColor, "%s", row.action.c_str());
                } else {
                    ImGui::TextUnformatted(row.action.c_str());
                }
                text_cell(row.ports);
            }
        }
        ImGui::EndTable();
    }
    // The clicked decision, in words: why the frame went where it went, and
    // what the switch learned from it.
    const std::size_t selected = tables.selected_decision.value_or(decisions.size());
    if (selected < decisions.size() && decisions[selected].device == device.id) {
        const DecisionRow row = decision_row(run.simulation.config, decisions[selected]);
        ImGui::TextWrapped("Frame %s: %s.", row.frame.c_str(), row.explanation.c_str());
        if (!row.learning.empty()) {
            ImGui::TextWrapped("It also %s.", row.learning.c_str());
        }
    } else {
        hint("Click a decision to see its frame and why it went there.");
    }
}

// The router's routing table (`ip route` on Linux), with the route the
// selected frame used highlighted.
void draw_routing_table(const RunSession& run, const DeviceConfig& device,
                        const FramesPanelState& frames) {
    ImGui::SeparatorText("Routing table");
    const std::vector<Route> table = routing_table(device);
    if (table.empty()) {
        hint("Empty: no interface has an address.");
        return;
    }
    std::optional<Route> used;
    const std::span<const Transmission> record = transmissions(run.simulation);
    if (frames.selected_frame.has_value() && (*frames.selected_frame < record.size())) {
        used = route_of_frame(run.simulation, device.id, record[*frames.selected_frame]);
    }
    if (!begin_live_table("routes", 4, table.size(), MaxTableRows)) {
        return;
    }
    ImGui::TableSetupColumn("Destination");
    ImGui::TableSetupColumn("Next hop");
    ImGui::TableSetupColumn("Interface");
    ImGui::TableSetupColumn("Kind");
    ImGui::TableHeadersRow();
    for (const Route& route : table) {
        const RouteRow row = route_row(device, route);
        ImGui::TableNextRow();
        if (used == route) {
            highlight_row(1.0f);
        }
        text_cell(row.destination);
        text_cell(row.next_hop);
        text_cell(row.interface);
        text_cell(row.kind);
    }
    ImGui::EndTable();
    if (used.has_value()) {
        hint("Highlighted: the route the selected frame used.");
    }
}

// A router's ARP caches, one per interface, as `ip neigh show dev eth0`.
void draw_router_arp_caches(const RunSession& run, const DeviceConfig& device,
                            const LiveTables& tables) {
    const std::optional<std::span<const ArpEntry>> cache = arp_cache(run.simulation, device.id);
    const std::span<const ArpEntry> entries = cache.value_or(std::span<const ArpEntry>{});
    const std::vector<RowState> states = arp_row_states(entries);
    const auto marks = tables.marks.find(device.id);
    const SimTime now = current_time(run.simulation);
    for (std::uint32_t i = 0; i < device.interfaces.size(); ++i) {
        const std::string title = "ARP cache of " + device.interfaces[i].name;
        ImGui::SeparatorText(title.c_str());
        const auto rows =
            static_cast<std::size_t>(std::ranges::count(entries, i, &ArpEntry::interface_index));
        if (rows == 0) {
            hint("Empty.");
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        if (begin_live_table("arp", 4, rows, MaxTableRows)) {
            ImGui::TableSetupColumn("Address");
            ImGui::TableSetupColumn("MAC address");
            ImGui::TableSetupColumn("Confirmed (s ago)");
            ImGui::TableSetupColumn("Expires in (s)");
            ImGui::TableHeadersRow();
            for (std::size_t e = 0; e < entries.size(); ++e) {
                if (entries[e].interface_index != i) {
                    continue;
                }
                const ArpEntryRow row = arp_entry_row(device, entries[e], now);
                ImGui::TableNextRow();
                if (marks != tables.marks.end()) {
                    highlight_row(highlight(marks->second, states[e].key, tables.real_time));
                }
                text_cell(row.address);
                text_cell(row.mac);
                text_cell(row.age);
                text_cell(row.left);
            }
            ImGui::EndTable();
        }
        ImGui::PopID();
    }
}

// What the router did with each packet, newest first, as draw_decisions() does
// for a switch.
void draw_router_decisions(const RunSession& run, const DeviceConfig& device, LiveTables& tables,
                           FramesPanelState& frames) {
    ImGui::SeparatorText("Decisions");
    const auto found = tables.router_decisions.find(device.id);
    if (found == tables.router_decisions.end() || found->second.empty()) {
        hint("None yet: the router has not handled a packet.");
        return;
    }
    const std::vector<std::size_t>& mine = found->second;
    const std::span<const RouterDecision> decisions = router_decisions(run.simulation);
    if (begin_live_table("router decisions", 4, mine.size(), MaxDecisionRows)) {
        ImGui::TableSetupColumn("Time (s)");
        ImGui::TableSetupColumn("No.");
        ImGui::TableSetupColumn("Action");
        ImGui::TableSetupColumn("Interfaces");
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(mine.size()));
        while (clipper.Step()) {
            for (int shown = clipper.DisplayStart; shown < clipper.DisplayEnd; ++shown) {
                const std::size_t index = mine[mine.size() - 1 - static_cast<std::size_t>(shown)];
                const RouterDecision& decision = decisions[index];
                const RouterDecisionRow row = router_decision_row(run.simulation.config, decision);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(index));
                if (ImGui::Selectable(row.time.c_str(), tables.selected_router_decision == index,
                                      ImGuiSelectableFlags_SpanAllColumns)) {
                    tables.selected_router_decision = index;
                    frames.show_frame = static_cast<std::size_t>(decision.transmission);
                }
                ImGui::PopID();
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", row.explanation.c_str());
                }
                text_cell(row.frame);
                text_cell(row.action);
                text_cell(row.interfaces);
            }
        }
        ImGui::EndTable();
    }
    const std::size_t selected = tables.selected_router_decision.value_or(decisions.size());
    if (selected < decisions.size() && decisions[selected].device == device.id) {
        const RouterDecisionRow row =
            router_decision_row(run.simulation.config, decisions[selected]);
        ImGui::TextWrapped("Frame %s: %s.", row.frame.c_str(), row.explanation.c_str());
    } else {
        hint("Click a decision to see its frame and why it went there.");
    }
}

std::string end_text(const design::Document& doc, const LinkEndpoint& end) {
    const DeviceConfig* device = design::find_device(doc, end.device);
    if (device == nullptr) {
        return "?";
    }
    std::string text = device->name;
    if (end.interface_index < device->interfaces.size()) {
        text += ' ';
        text += device->interfaces[end.interface_index].name;
    }
    return text;
}

// What the cable in one port of a switch leads to: "PC-1 eth0", or empty.
std::string port_peer(const design::Document& doc, DeviceId device, std::uint32_t port) {
    const LinkConfig* link = design::link_at(doc, device, port);
    if (link == nullptr) {
        return {};
    }
    const bool on_a = (link->a.device == device) && (link->a.interface_index == port);
    return end_text(doc, on_a ? link->b : link->a);
}

// Every port of a switch: its name, its MAC address and what it is plugged
// into, so the names on the diagram can be matched with the switch's table.
void draw_port_table(const design::Document& doc, const DeviceConfig& device) {
    ImGui::SeparatorText("Ports");
    // NOLINTBEGIN(bugprone-signed-bitwise): ImGui's flags are int enums.
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX |
                                  ImGuiTableFlags_ScrollY;
    // NOLINTEND(bugprone-signed-bitwise)
    // Up to ten rows tall, then a scroll bar: a 48-port switch would push
    // the problems out of sight.
    constexpr std::size_t MaxRows = 10;
    const auto rows = static_cast<float>(std::min(device.interfaces.size(), MaxRows) + 1);
    const ImVec2 size{0.0f, (rows * ImGui::GetFrameHeight()) + ImGui::GetStyle().ScrollbarSize};
    if (!ImGui::BeginTable("ports", 3, flags, size)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Port");
    ImGui::TableSetupColumn("MAC address");
    ImGui::TableSetupColumn("Connected to");
    ImGui::TableHeadersRow();
    for (std::uint32_t port = 0; port < device.interfaces.size(); ++port) {
        const InterfaceConfig& interface = device.interfaces[port];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(interface.name.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(to_string(interface.mac).c_str());
        ImGui::TableNextColumn();
        const std::string peer = port_peer(doc, device.id, port);
        if (peer.empty()) {
            ImGui::TextDisabled("free");
        } else {
            ImGui::TextUnformatted(peer.c_str());
        }
    }
    ImGui::EndTable();
}

// A switch: its name and port count, then its ports. A switch has no address
// and no gateway: it forwards frames, it sends none of its own.
void draw_switch(design::Document& doc, const DeviceConfig& device, PropertiesState& state,
                 const ProblemList& problems, const RunView& view, StatusMessage& status) {
    const Item item = device_item(device.id);
    ImGui::TextUnformatted(device.name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("(switch)");
    ImGui::Separator();
    if (view.run == nullptr) {
        text_field("Name", "", FieldKey{item, Field::Name}, doc, state, status);
        text_field("Ports", "2 to 48", FieldKey{item, Field::PortCount}, doc, state, status);
    } else {
        value_row("Name", device.name);
        value_row("Ports", std::to_string(device.interfaces.size()));
    }
    draw_item_problems(problems, item);
    if ((view.run != nullptr) && (view.tables != nullptr) && (view.frames != nullptr)) {
        // What the switch has learned and done so far: the reason to select
        // it during a run, so it comes before the ports.
        draw_mac_table(*view.run, device, *view.tables);
        draw_decisions(*view.run, device, *view.tables, *view.frames);
    }
    draw_port_table(doc, device);
}

// A table whose columns with text fields share what the others leave.
bool begin_settings_table(const char* id, int columns) {
    // NOLINTBEGIN(bugprone-signed-bitwise): ImGui's flags are int enums.
    const ImGuiTableFlags flags =
        ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
    // NOLINTEND(bugprone-signed-bitwise)
    return ImGui::BeginTable(id, columns, flags);
}

// Every interface of a router: its name, its address and what it is plugged
// into. Hovering the name shows the MAC address. read_only during a run.
void draw_router_interfaces(design::Document& doc, const DeviceConfig& device,
                            PropertiesState& state, bool read_only, StatusMessage& status) {
    ImGui::SeparatorText("Interfaces");
    if (!begin_settings_table("interfaces", 3)) {
        return;
    }
    ImGui::TableSetupColumn("Name");
    ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Connected to");
    ImGui::TableHeadersRow();
    const Item item = device_item(device.id);
    // The size is read on every turn: a field above may have changed it.
    for (std::uint32_t i = 0; i < device.interfaces.size(); ++i) {
        const InterfaceConfig& interface = device.interfaces[i];
        const FieldKey key{.item = item, .field = Field::Address, .index = i};
        ImGui::TableNextRow();
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(interface.name.c_str());
        ImGui::SetItemTooltip("MAC %s", to_string(interface.mac).c_str());
        ImGui::TableNextColumn();
        if (read_only) {
            const std::string address = field_text(doc, key);
            ImGui::TextUnformatted(address.empty() ? "none" : address.c_str());
        } else {
            const std::string name = "Address of " + interface.name;
            field_input("##address", name.c_str(), "192.0.2.254/24", key, doc, state, status);
        }
        ImGui::TableNextColumn();
        const std::string peer = port_peer(doc, device.id, i);
        if (peer.empty()) {
            ImGui::TextDisabled("free");
        } else {
            ImGui::TextUnformatted(peer.c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

// A router's static routes, a row each, with the row being added (RouteDraft)
// after them.
void draw_router_routes(design::Document& doc, const DeviceConfig& device, PropertiesState& state,
                        bool read_only, StatusMessage& status) {
    ImGui::SeparatorText("Static routes");
    const Item item = device_item(device.id);
    const bool adding = !read_only && state.draft.has_value() && (state.draft->router == device.id);
    if (device.routes.empty() && !adding) {
        hint("None.");
    } else if (begin_settings_table("routes", read_only ? 2 : 3)) {
        ImGui::TableSetupColumn("Destination", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Next hop", ImGuiTableColumnFlags_WidthStretch);
        if (!read_only) {
            ImGui::TableSetupColumn("##remove");
        }
        ImGui::TableHeadersRow();
        std::optional<std::size_t> removed;
        // Both sizes are read on every turn: a field may add the draft's route.
        for (std::uint32_t i = 0;
             i < device.routes.size() +
                     ((state.draft.has_value() && !read_only) ? std::size_t{1} : std::size_t{0});
             ++i) {
            const FieldKey destination{.item = item, .field = Field::RouteDestination, .index = i};
            const FieldKey next_hop{.item = item, .field = Field::RouteNextHop, .index = i};
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            if (read_only) {
                ImGui::TextUnformatted(field_text(doc, destination).c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(field_text(doc, next_hop).c_str());
            } else {
                field_input("##destination", "Destination", "0.0.0.0/0", destination, doc, state,
                            status);
                ImGui::TableNextColumn();
                field_input("##next_hop", "Next hop", "192.0.2.1", next_hop, doc, state, status);
                ImGui::TableNextColumn();
                if (ImGui::Button("x")) {
                    removed = i;
                }
                ImGui::SetItemTooltip("Remove this route");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        // After the loop, so no row is drawn from a list that just shrank.
        if (removed.has_value()) {
            if (const Result<void> done = remove_route_row(state, doc, device.id, *removed);
                !done) {
                set_error(status, done.error().message);
            } else {
                set_status(status, "Route removed");
            }
        }
    }
    if (read_only) {
        return;
    }
    ImGui::BeginDisabled(state.draft.has_value());
    if (ImGui::Button("Add route")) {
        begin_route(state, device.id);
    }
    ImGui::EndDisabled();
    hint("The subnets of the interfaces need no route. 0.0.0.0/0 is the default route.");
}

// A router: its name and interface count, its interfaces and its static
// routes. It has no default gateway: its default route is one of its routes.
void draw_router(design::Document& doc, const DeviceConfig& device, PropertiesState& state,
                 const ProblemList& problems, const RunView& view, StatusMessage& status) {
    const Item item = device_item(device.id);
    ImGui::TextUnformatted(device.name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("(router)");
    ImGui::Separator();
    const bool running = (view.run != nullptr);
    if (running) {
        value_row("Name", device.name);
    } else {
        text_field("Name", "", FieldKey{item, Field::Name}, doc, state, status);
        text_field("Interfaces", "2 to 16", FieldKey{item, Field::PortCount}, doc, state, status);
    }
    draw_item_problems(problems, item);
    if (running && (view.tables != nullptr) && (view.frames != nullptr)) {
        // What the router knows and did: the reason to select it during a run.
        // Its static routes are lines of the routing table.
        draw_routing_table(*view.run, device, *view.frames);
        draw_router_arp_caches(*view.run, device, *view.tables);
        draw_router_decisions(*view.run, device, *view.tables, *view.frames);
        draw_router_interfaces(doc, device, state, running, status);
        return;
    }
    draw_router_interfaces(doc, device, state, running, status);
    draw_router_routes(doc, device, state, running, status);
}

void draw_device(design::Document& doc, const DeviceConfig& device, PropertiesState& state,
                 const ProblemList& problems, const RunView& view, StatusMessage& status) {
    if (device.kind == DeviceKind::Switch) {
        draw_switch(doc, device, state, problems, view, status);
        return;
    }
    if (device.kind == DeviceKind::Router) {
        draw_router(doc, device, state, problems, view, status);
        return;
    }
    const RunSession* run = view.run;
    const Item item = device_item(device.id);
    ImGui::TextUnformatted(device.name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("(host)");
    ImGui::Separator();

    const bool has_interface = !device.interfaces.empty();
    if (run == nullptr) {
        text_field("Name", "", FieldKey{item, Field::Name}, doc, state, status);
        if (has_interface) {
            text_field("Address", "none, such as 192.168.1.10/24", FieldKey{item, Field::Address},
                       doc, state, status);
        }
        text_field("Gateway", "none, such as 192.168.1.1", FieldKey{item, Field::Gateway}, doc,
                   state, status);
    } else {
        value_row("Name", device.name);
        value_row("Address", field_text(doc, FieldKey{item, Field::Address}));
        value_row("Gateway", field_text(doc, FieldKey{item, Field::Gateway}));
    }
    if (has_interface) {
        const InterfaceConfig& interface = device.interfaces.front();
        value_row("MAC", to_string(interface.mac) + " (" + interface.name + ")");
    }
    draw_item_problems(problems, item);
    if ((run != nullptr) && (view.tables != nullptr)) {
        // The design cannot change during a run, so the run's copy of this
        // device is the same as the document's.
        draw_arp_cache(*run, device, *view.tables);
    }
}

constexpr std::array<LinkSpeed, 3> Speeds{
    LinkSpeed::Mbps10,
    LinkSpeed::Mbps100,
    LinkSpeed::Mbps1000,
};

std::string speed_text(LinkSpeed speed) {
    return std::to_string(static_cast<unsigned>(speed)) + " Mb/s";
}

void draw_speed_choice(design::Document& doc, const LinkConfig& link, StatusMessage& status) {
    row_label("Speed");
    ImGui::SetNextItemWidth(-1.0f);
    if (!ImGui::BeginCombo("##speed", speed_text(link.speed).c_str())) {
        return;
    }
    for (const LinkSpeed speed : Speeds) {
        const bool chosen = (speed == link.speed);
        if (ImGui::Selectable(speed_text(speed).c_str(), chosen) && !chosen) {
            if (const Result<void> set = design::set_link_speed(doc, link.id, speed); !set) {
                set_error(status, set.error().message);
            } else {
                set_status(status, "Speed set to " + speed_text(speed));
            }
        }
        if (chosen) {
            ImGui::SetItemDefaultFocus();
        }
    }
    ImGui::EndCombo();
}

// During a run: each direction's queue, at the sending end of the cable, with
// the frames waiting in it and how many it dropped since the run started.
void draw_link_queues(const RunSession& run, const LinkConfig& link) {
    ImGui::SeparatorText("Queues");
    for (const Direction direction : {Direction::AToB, Direction::BToA}) {
        const std::optional<QueueView> view = queue_view(run.simulation, link.id, direction);
        if (!view.has_value()) {
            continue;
        }
        const QueueView& queue = *view;
        ImGui::TextUnformatted(queue_direction_text(run.simulation.config, queue).c_str());
        ImGui::Indent();
        if (queue.dropped > 0) {
            ImGui::TextColored(DroppedColor, "%s", queue_summary(queue).c_str());
        } else {
            ImGui::TextUnformatted(queue_summary(queue).c_str());
        }
        ImGui::Unindent();
    }
    hint("A frame that finds the sender busy waits in its queue (queuing delay); one that "
         "finds the queue full is dropped (packet loss).");
}

void draw_link(design::Document& doc, const LinkConfig& link, PropertiesState& state,
               const ProblemList& problems, const RunSession* run, StatusMessage& status) {
    const Item item = link_item(link.id);
    ImGui::TextUnformatted("Cable");
    ImGui::SameLine();
    ImGui::TextDisabled("%s  <->  %s", end_text(doc, link.a).c_str(),
                        end_text(doc, link.b).c_str());
    ImGui::Separator();
    if (run == nullptr) {
        draw_speed_choice(doc, link, status);
        text_field("Delay", "such as 500 ns or 5 us", FieldKey{item, Field::Delay}, doc, state,
                   status);
        text_field("Queue", "frames", FieldKey{item, Field::QueueCapacity}, doc, state, status);
    } else {
        value_row("Speed", speed_text(link.speed));
        value_row("Delay", format_duration(link.propagation_delay));
        value_row("Queue", std::to_string(link.queue_capacity) +
                               ((link.queue_capacity == 1) ? " frame" : " frames"));
    }
    draw_item_problems(problems, item);
    if (run != nullptr) {
        draw_link_queues(*run, link);
    }
}

const char* item_name(const design::Document& doc, const Item& item) {
    if (item.kind == ItemKind::Device) {
        const DeviceConfig* device = design::find_device(doc, item.device);
        return (device != nullptr) ? device->name.c_str() : "?";
    }
    if (item.kind == ItemKind::Link) {
        return "cable";
    }
    return "-";
}

} // namespace

void draw_properties_panel(const char* title, design::Document& doc, const Item& selection,
                           PropertiesState& state, const ProblemList& problems, const RunView& view,
                           StatusMessage& status) {
    const RunSession* run = view.run;
    // Text typed for another item is dropped before anything is drawn.
    follow_selection(state, selection);
    drop_stale_edit(state, doc);
    if (run != nullptr) {
        // Nothing can be edited during a run.
        cancel_edit(state);
    }
    if (!ImGui::Begin(title)) {
        ImGui::End();
        return;
    }
    // Each item gets its own ImGui ids, so a field of PC-1 and the same field
    // of PC-2 are different widgets: ImGui's own state for one (the cursor,
    // the text it holds while typing) never carries over to the other.
    switch (selection.kind) {
        case ItemKind::None:
            ImGui::TextDisabled(
                "Select a host, a switch, a router or a cable to see its settings.");
            break;
        case ItemKind::Device:
            if (const DeviceConfig* device = design::find_device(doc, selection.device)) {
                ImGui::PushID(static_cast<int>(device->id.value));
                draw_device(doc, *device, state, problems, view, status);
                ImGui::PopID();
            }
            break;
        case ItemKind::Link:
            if (const LinkConfig* link = design::find_link(doc, selection.link)) {
                ImGui::PushID("link");
                ImGui::PushID(static_cast<int>(link->id.value));
                draw_link(doc, *link, state, problems, view.run, status);
                ImGui::PopID();
                ImGui::PopID();
            }
            break;
    }
    ImGui::End();
}

void draw_problems_panel(const char* title, const design::Document& doc,
                         const ProblemList& problems, CanvasState& canvas) {
    if (!ImGui::Begin(title)) {
        ImGui::End();
        return;
    }
    if (problems.problems.empty()) {
        ImGui::TextColored(GoodColor, "No problems: the design can run.");
        ImGui::End();
        return;
    }
    // NOLINTBEGIN(bugprone-signed-bitwise): ImGui's flags are int enums.
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit;
    // NOLINTEND(bugprone-signed-bitwise)
    if (!ImGui::BeginTable("problems", 3, flags)) {
        ImGui::End();
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Kind");
    ImGui::TableSetupColumn("Item");
    ImGui::TableSetupColumn("Problem", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    for (std::size_t i = 0; i < problems.problems.size(); ++i) {
        const Problem& problem = problems.problems[i];
        const Item item = problem_item(problem);
        const bool error = (problem.severity == Severity::Error);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(i));
        // A selectable that spans the row: a click anywhere on it selects.
        if (ImGui::Selectable("##row", canvas.selection == item,
                              ImGuiSelectableFlags_SpanAllColumns) &&
            item.kind != ItemKind::None) {
            canvas.selection = item;
        }
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::TextColored(error ? ErrorColor : WarningColor, "%s", error ? "Error" : "Warning");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(item_name(doc, item));
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", problem.message.c_str());
    }
    ImGui::EndTable();
    ImGui::End();
}

} // namespace netsim::designer
