#include "follow_view.hpp"

#include <netsim/design/document.hpp>
#include <netsim/dissect.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/packet_trace.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "byte_marks.hpp"
#include "canvas_panel.hpp"
#include "canvas_view.hpp"
#include "frame_inspector.hpp"
#include "packet_comparison.hpp"
#include "run_session.hpp"

namespace netsim::designer {

namespace {

// Behind a field or a byte that differs between the two frames.
constexpr ImVec4 DifferentColor{0.62f, 0.45f, 0.10f, 0.75f};

constexpr int HopColumns = 8;
// The hop list shows at most this many rows before it scrolls.
constexpr std::size_t MaxHopRows = 5;

const char* device_name(const design::Document& doc, DeviceId device) {
    const DeviceConfig* config = design::find_device(doc, device);
    return (config != nullptr) ? config->name.c_str() : "?";
}

std::string protocol_name(std::uint8_t protocol) {
    if (protocol == Ipv4ProtocolIcmp) {
        return "ICMP";
    }
    if (protocol == Ipv4ProtocolTcp) {
        return "TCP";
    }
    if (protocol == Ipv4ProtocolUdp) {
        return "UDP";
    }
    return "protocol " + std::to_string(protocol);
}

std::string title_of(const PacketId& id) {
    constexpr const char* Digits = "0123456789abcdef";
    std::string text = "Following " + protocol_name(id.protocol) + " " + to_string(id.source) +
                       " -> " + to_string(id.destination) + ", identification 0x";
    for (unsigned shift = 12;; shift -= 4) {
        text += Digits[(unsigned{id.identification} >> shift) & 0x0FU];
        if (shift == 0) {
            break;
        }
    }
    return text;
}

// Adds what was sent since last frame: hops of the packet, and errors about it.
void update_follow(FollowState& follow, const Simulation& simulation) {
    const std::span<const Transmission> record = transmissions(simulation);
    if (follow.checked >= record.size()) {
        return;
    }
    for (const std::size_t hop : find_packet(record, follow.id, follow.checked)) {
        follow.hops.push_back(hop);
    }
    // An error crosses several links too: keep the first frame of each.
    for (const std::size_t error : find_errors_about(record, follow.id, follow.checked)) {
        const std::optional<PacketId> id = packet_id(record[error].frame);
        const bool listed = std::ranges::any_of(
            follow.errors, [&](std::size_t other) { return packet_id(record[other].frame) == id; });
        if (!listed) {
            follow.errors.push_back(error);
        }
    }
    follow.checked = record.size();
    if (!follow.chosen) {
        const auto [first, second] = default_hops(simulation, follow.hops);
        follow.first = first;
        follow.second = second;
    }
}

void draw_hops(const design::Document& doc, const RunSession& run, FollowState& follow,
               CanvasState& canvas) {
    const std::span<const Transmission> record = transmissions(run.simulation);
    const SimTime now = current_time(run.simulation);
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
    // NOLINTEND(bugprone-signed-bitwise)
    const ImGuiTableColumnFlags fixed = ImGuiTableColumnFlags_WidthFixed;
    const std::size_t rows = std::min(follow.hops.size(), MaxHopRows);
    // A row holds a radio button, plus the padding of its cell; one more for the header.
    const float row_height = ImGui::GetFrameHeight() + (2.0f * ImGui::GetStyle().CellPadding.y);
    const float height = row_height * static_cast<float>(rows + 1);
    if (!ImGui::BeginTable("hops", HopColumns, flags, ImVec2{0.0f, height})) {
        return;
    }
    const float digit = ImGui::CalcTextSize("0").x;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("A", fixed, ImGui::GetFrameHeight());
    ImGui::TableSetupColumn("B", fixed, ImGui::GetFrameHeight());
    ImGui::TableSetupColumn("No.", fixed, digit * 5.0f);
    ImGui::TableSetupColumn("Time (s)", fixed, digit * 12.0f);
    ImGui::TableSetupColumn("Link");
    ImGui::TableSetupColumn("From -> To");
    ImGui::TableSetupColumn("TTL", fixed, digit * 4.0f);
    ImGui::TableSetupColumn("Outcome", fixed, digit * 11.0f);
    ImGui::TableHeadersRow();

    for (std::size_t hop = 0; hop < follow.hops.size(); ++hop) {
        const Transmission& transmission = record[follow.hops[hop]];
        const std::optional<DeviceId> to = receiver(run.simulation, transmission);
        ImGui::TableNextRow();
        ImGui::PushID(static_cast<int>(hop));
        ImGui::TableNextColumn();
        if (ImGui::RadioButton("##a", follow.first == hop)) {
            follow.first = hop;
            follow.chosen = true;
        }
        ImGui::TableNextColumn();
        if (ImGui::RadioButton("##b", follow.second == hop)) {
            follow.second = hop;
            follow.chosen = true;
        }
        ImGui::TableNextColumn();
        // A click on the number points at the cable in the diagram.
        const std::string number = std::to_string(frame_number(transmission));
        if (ImGui::Selectable(number.c_str(), false)) {
            canvas.selection = transmission.link.has_value() ? link_item(*transmission.link)
                                                             : device_item(transmission.sender);
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(format_seconds(transmission.start_time).c_str());
        ImGui::TableNextColumn();
        const LinkConfig* link =
            transmission.link.has_value() ? design::find_link(doc, *transmission.link) : nullptr;
        std::string cable = "-";
        if (link != nullptr) {
            cable = device_name(doc, link->a.device);
            cable += " <-> ";
            cable += device_name(doc, link->b.device);
        }
        ImGui::TextUnformatted(cable.c_str());
        ImGui::TableNextColumn();
        std::string way = device_name(doc, transmission.sender);
        way += " -> ";
        way += to.has_value() ? device_name(doc, *to) : "-";
        ImGui::TextUnformatted(way.c_str());
        ImGui::TableNextColumn();
        if (const std::optional<ReceivedIpv4Header> header = frame_ipv4_header(transmission.frame);
            header) {
            const std::string ttl = std::to_string(header->header.ttl);
            ImGui::TextUnformatted(ttl.c_str());
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(outcome_text(transmission, now));
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void draw_fields(FollowState& follow, const Transmission& first, const Transmission& second) {
    ImGui::Checkbox("Only differences", &follow.only_differences);
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    const ImGuiTableFlags flags =
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
    // NOLINTEND(bugprone-signed-bitwise)
    if (!ImGui::BeginTable("compare", 3, flags)) {
        return;
    }
    const std::string first_name = "A: frame " + std::to_string(frame_number(first));
    const std::string second_name = "B: frame " + std::to_string(frame_number(second));
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Field");
    ImGui::TableSetupColumn(first_name.c_str());
    ImGui::TableSetupColumn(second_name.c_str());
    ImGui::TableHeadersRow();
    const ImU32 different = ImGui::ColorConvertFloat4ToU32(DifferentColor);
    for (const ComparedRow& row : follow.rows) {
        if (follow.only_differences && !row.differs) {
            continue;
        }
        ImGui::TableNextRow();
        if (row.differs) {
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, different);
        }
        ImGui::TableNextColumn();
        const std::string label = std::string(std::size_t{row.depth} * 3, ' ') + row.label;
        ImGui::TextUnformatted(label.c_str());
        ImGui::TableNextColumn();
        const std::string left = row.first.value_or("-");
        ImGui::TextUnformatted(left.c_str());
        // A layer's summary is often wider than the column.
        ImGui::SetItemTooltip("%s", left.c_str());
        ImGui::TableNextColumn();
        const std::string right = row.second.value_or("-");
        ImGui::TextUnformatted(right.c_str());
        ImGui::SetItemTooltip("%s", right.c_str());
    }
    ImGui::EndTable();
}

// The bytes of one frame, those that are not the same in `other` marked.
void draw_bytes(const char* name, const Transmission& transmission, const Transmission& other,
                ImFont* monospace) {
    const std::string heading = name + std::to_string(frame_number(transmission));
    ImGui::SeparatorText(heading.c_str());
    if (monospace != nullptr) {
        ImGui::PushFont(monospace, monospace->LegacySize);
    }
    const std::span<const std::uint8_t> frame = transmission.frame;
    const float char_width = character_width();
    const float line_height = ImGui::GetTextLineHeight();
    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::ColorConvertFloat4ToU32(DifferentColor);
    for (std::size_t line = 0; line < byte_view_line_count(frame.size()); ++line) {
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const std::size_t line_first = line * BytesPerLine;
        const std::size_t count = std::min(BytesPerLine, frame.size() - line_first);
        for (std::size_t column = 0; column < count; ++column) {
            const std::size_t at = line_first + column;
            if (byte_differs(frame, other.frame, at)) {
                const bool next = (column + 1 < count) && byte_differs(frame, other.frame, at + 1);
                mark_byte(draw_list, start, char_width, line_height, column, next, color);
            }
        }
        ImGui::TextUnformatted(byte_view_line(frame, line).c_str());
    }
    if (monospace != nullptr) {
        ImGui::PopFont();
    }
}

} // namespace

FollowRequest draw_follow_view(const design::Document& doc, const RunSession& run,
                               FollowState& follow, CanvasState& canvas, ImFont* monospace) {
    FollowRequest request;
    update_follow(follow, run.simulation);
    const std::span<const Transmission> record = transmissions(run.simulation);

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(title_of(follow.id).c_str());
    ImGui::SameLine();
    if (ImGui::Button("All frames")) {
        request.close = true;
    }
    for (const std::size_t error : follow.errors) {
        const std::string label =
            "ICMP error about it: frame " + std::to_string(frame_number(record[error]));
        if (ImGui::SmallButton(label.c_str())) {
            request.close = true;
            request.show_frame = error;
        }
    }
    if (follow.hops.empty()) {
        return request;
    }

    draw_hops(doc, run, follow, canvas);
    const std::size_t first_index = follow.hops[follow.first];
    const std::size_t second_index = follow.hops[follow.second];
    const Transmission& first = record[first_index];
    const Transmission& second = record[second_index];
    const std::pair pair{first_index, second_index};
    if (follow.compared != pair) {
        follow.compared = pair;
        follow.rows = compare_dissections(dissect_frame(first.frame), dissect_frame(second.frame));
    }
    if (ImGui::BeginTabBar("comparison")) {
        if (ImGui::BeginTabItem("Fields")) {
            draw_fields(follow, first, second);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Bytes")) {
            if (ImGui::BeginChild("both bytes", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_None,
                                  ImGuiWindowFlags_HorizontalScrollbar)) {
                draw_bytes("A: frame ", first, second, monospace);
                draw_bytes("B: frame ", second, first, monospace);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    return request;
}

} // namespace netsim::designer
