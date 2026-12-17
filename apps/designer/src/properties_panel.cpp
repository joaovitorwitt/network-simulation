#include "properties_panel.hpp"

#include <netsim/design/document.hpp>
#include <netsim/host.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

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
#include "properties.hpp"
#include "run_session.hpp"
#include "text_input.hpp"

namespace netsim::designer {

namespace {

constexpr ImVec4 ErrorColor{1.0f, 0.45f, 0.40f, 1.0f};
constexpr ImVec4 WarningColor{0.95f, 0.80f, 0.35f, 1.0f};
constexpr ImVec4 GoodColor{0.45f, 0.85f, 0.50f, 1.0f};
// The background of a field whose text was refused.
constexpr ImVec4 ErrorFieldColor{0.45f, 0.12f, 0.12f, 1.0f};

// Labels are this many font heights wide, so the fields line up.
constexpr float LabelWidthInFonts = 5.0f;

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

// One text field, edited as properties.hpp describes. ImGui is "immediate
// mode": nothing remembers the field between frames but us. Each frame we
// hand it the text to show, then ask what happened to it:
//
//     IsItemActivated     it just got the keyboard: start an edit
//     (every frame)       copy what ImGui has into the edit
//     IsItemDeactivated   Enter, Tab or a click elsewhere: commit the text
//                         (Escape also deactivates it: then cancel)
void text_field(const char* label, const char* hint, const FieldKey& key, design::Document& doc,
                PropertiesState& state, StatusMessage& status) {
    const bool own_text = state.edit.has_value() && state.edit->key == key;
    std::string text = own_text ? state.edit->text : field_text(doc, key);
    const bool refused = own_text && !state.edit->error.empty();

    row_label(label);
    if (refused) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ErrorFieldColor);
        ImGui::PushStyleColor(ImGuiCol_Border, ErrorColor);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    }
    ImGui::SetNextItemWidth(-1.0f); // to the panel's right edge
    const std::string id = std::string{"##"} + label;
    input_text(id.c_str(), hint, text);
    if (refused) {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }

    if (ImGui::IsItemActivated()) {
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
                set_status(status, std::string{label} + " set");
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

// The host's ARP cache, as the run has it now.
void draw_arp_cache(const RunSession& run, const DeviceConfig& device) {
    ImGui::SeparatorText("ARP cache");
    const std::optional<std::span<const ArpEntry>> cache = arp_cache(run.simulation, device.id);
    if (!cache.has_value() || cache->empty()) {
        ImGui::TextDisabled("Empty: this host has not learned any address yet.");
        return;
    }
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    // Each column as wide as its text; a scroll bar when the panel is narrower.
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
    // NOLINTEND(bugprone-signed-bitwise)
    // With ScrollX the table needs a height: the rows, the header and room for
    // the scroll bar.
    const auto rows = static_cast<float>(cache->size() + 1);
    const ImVec2 size{0.0f, (rows * ImGui::GetFrameHeight()) + ImGui::GetStyle().ScrollbarSize};
    if (!ImGui::BeginTable("arp", 4, flags, size)) {
        return;
    }
    ImGui::TableSetupColumn("Address");
    ImGui::TableSetupColumn("MAC address");
    ImGui::TableSetupColumn("Interface");
    ImGui::TableSetupColumn("Confirmed (s)");
    ImGui::TableHeadersRow();
    for (const ArpEntry& entry : *cache) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(to_string(entry.address).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(to_string(entry.mac).c_str());
        ImGui::TableNextColumn();
        const bool known = entry.interface_index < device.interfaces.size();
        ImGui::TextUnformatted(known ? device.interfaces[entry.interface_index].name.c_str() : "?");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(format_seconds(entry.confirmed_at).c_str());
    }
    ImGui::EndTable();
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
                 const ProblemList& problems, const RunSession* run, StatusMessage& status) {
    const Item item = device_item(device.id);
    ImGui::TextUnformatted(device.name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("(switch)");
    ImGui::Separator();
    if (run == nullptr) {
        text_field("Name", "", FieldKey{item, Field::Name}, doc, state, status);
        text_field("Ports", "2 to 48", FieldKey{item, Field::PortCount}, doc, state, status);
    } else {
        value_row("Name", device.name);
        value_row("Ports", std::to_string(device.interfaces.size()));
    }
    draw_item_problems(problems, item);
    draw_port_table(doc, device);
}

void draw_device(design::Document& doc, const DeviceConfig& device, PropertiesState& state,
                 const ProblemList& problems, const RunSession* run, StatusMessage& status) {
    if (device.kind == DeviceKind::Switch) {
        draw_switch(doc, device, state, problems, run, status);
        return;
    }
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
    if (run != nullptr) {
        // The design cannot change during a run, so the run's copy of this
        // device is the same as the document's.
        draw_arp_cache(*run, device);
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
        value_row("Queue", std::to_string(link.queue_capacity) + " frames");
    }
    draw_item_problems(problems, item);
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
                           PropertiesState& state, const ProblemList& problems,
                           const RunSession* run, StatusMessage& status) {
    // Text typed for another item is dropped before anything is drawn.
    follow_selection(state, selection);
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
            ImGui::TextDisabled("Select a host, a switch or a cable to see its settings.");
            break;
        case ItemKind::Device:
            if (const DeviceConfig* device = design::find_device(doc, selection.device)) {
                ImGui::PushID(static_cast<int>(device->id.value));
                draw_device(doc, *device, state, problems, run, status);
                ImGui::PopID();
            }
            break;
        case ItemKind::Link:
            if (const LinkConfig* link = design::find_link(doc, selection.link)) {
                ImGui::PushID("link");
                ImGui::PushID(static_cast<int>(link->id.value));
                draw_link(doc, *link, state, problems, run, status);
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
