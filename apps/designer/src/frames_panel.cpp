#include "frames_panel.hpp"

#include <netsim/design/document.hpp>
#include <netsim/dissect.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "canvas_panel.hpp"
#include "canvas_view.hpp"
#include "frame_inspector.hpp"
#include "queues.hpp"
#include "run_session.hpp"

namespace netsim::designer {

namespace {

// Why a switch sent the selected frame: flooded in the canvas's flood color.
constexpr ImVec4 FloodedTextColor{1.00f, 0.62f, 0.30f, 1.0f};
constexpr ImVec4 ReasonTextColor{0.70f, 0.76f, 0.84f, 1.0f};
constexpr ImVec4 ErrorColor{1.0f, 0.45f, 0.40f, 1.0f};
// A dropped frame, in the red of the drop marks on the diagram.
constexpr ImVec4 DroppedTextColor{1.00f, 0.42f, 0.38f, 1.0f};
// The selected field's bytes, and the byte under the mouse.
constexpr ImVec4 SelectedBytesColor{0.26f, 0.46f, 0.78f, 0.90f};
constexpr ImVec4 HoveredByteColor{0.50f, 0.50f, 0.55f, 0.45f};

// The list takes this share of the panel's height; the inspector the rest.
constexpr float ListShare = 0.35f;
constexpr float MinListRows = 3.0f;
// The field tree is never narrower than this share of the inspector.
constexpr float MinTreeShare = 0.30f;
// The widest line of the byte view, in characters: ascii_column(15) + 1.
constexpr float ByteViewCharacters = 74.0f;

constexpr int ColumnCount = 8;

// The device's name, or "?" if it is not in the design.
const char* device_name(const design::Document& doc, DeviceId device) {
    const DeviceConfig* config = design::find_device(doc, device);
    return (config != nullptr) ? config->name.c_str() : "?";
}

// "PC-1 <-> PC-2", or "link 3" if its devices are gone.
std::string link_name(const design::Document& doc, LinkId link) {
    const LinkConfig* config = design::find_link(doc, link);
    if (config == nullptr) {
        return "link " + std::to_string(link.value);
    }
    return std::string{device_name(doc, config->a.device)} + " <-> " +
           device_name(doc, config->b.device);
}

// The width of one character of the current font, if it is monospace.
// CalcTextSize rounds a width up to a whole pixel, so one character would
// measure 8 pixels where it advances 7.27, and the error would add up along a
// line: a whole line is measured instead, and divided.
float character_width() {
    const std::string line(static_cast<std::size_t>(ByteViewCharacters), '0');
    return ImGui::CalcTextSize(line.c_str()).x / ByteViewCharacters;
}

void hint_text(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

bool shown(const FramesPanelState& panel, const Transmission& transmission) {
    return !panel.only_link.has_value() || (transmission.link == panel.only_link);
}

// Adds the transmissions sent since last frame to the rows.
void update_rows(FramesPanelState& panel, std::span<const Transmission> record) {
    for (std::size_t i = panel.rows_checked; i < record.size(); ++i) {
        if (shown(panel, record[i])) {
            panel.rows.push_back(i);
        }
    }
    panel.rows_checked = record.size();
}

// Shows all frames, or only those on one link: the rows are rebuilt.
void set_link_filter(FramesPanelState& panel, std::optional<LinkId> link) {
    panel.only_link = link;
    panel.rows.clear();
    panel.rows_checked = 0;
    panel.rows_seen = 0;
}

// Selects a frame in the list and dissects it.
void choose_frame(FramesPanelState& panel, std::span<const Transmission> record,
                  std::size_t index) {
    if (panel.selected_frame != index) {
        panel.selected_frame = index;
        panel.dissection = dissect_frame(record[index].frame);
        panel.selected_node.reset();
        panel.reveal_node = false;
    }
}

void select_frame(FramesPanelState& panel, std::span<const Transmission> record, std::size_t index,
                  CanvasState& canvas) {
    choose_frame(panel, record, index);
    const Transmission& transmission = record[index];
    // Point at it in the diagram: its cable, or the device that could not
    // send it.
    canvas.selection = transmission.link.has_value() ? link_item(*transmission.link)
                                                     : device_item(transmission.sender);
}

// "Only the frames on PC-1 <-> PC-2 [Show all]", or the offer to filter when a
// link is selected in the diagram.
void draw_link_filter(const design::Document& doc, FramesPanelState& panel,
                      const CanvasState& canvas) {
    if (panel.only_link.has_value()) {
        ImGui::AlignTextToFramePadding();
        const std::string text = "Showing only the frames on " + link_name(doc, *panel.only_link);
        ImGui::TextUnformatted(text.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Show all")) {
            set_link_filter(panel, std::nullopt);
        }
        return;
    }
    if (canvas.selection.kind == ItemKind::Link) {
        const std::string label =
            "Show only the frames on " + link_name(doc, canvas.selection.link);
        if (ImGui::SmallButton(label.c_str())) {
            set_link_filter(panel, canvas.selection.link);
        }
    }
}

void draw_frame_list(const design::Document& doc, const RunSession& run, FramesPanelState& panel,
                     CanvasState& canvas, float height) {
    const std::span<const Transmission> record = transmissions(run.simulation);
    const SimTime now = current_time(run.simulation);

    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_SizingStretchProp;
    const ImGuiTableColumnFlags fixed = ImGuiTableColumnFlags_WidthFixed;
    // NOLINTEND(bugprone-signed-bitwise)
    if (!ImGui::BeginTable("frames", ColumnCount, flags, ImVec2{0.0f, height})) {
        return;
    }
    const float digit = ImGui::CalcTextSize("0").x;
    ImGui::TableSetupScrollFreeze(0, 1); // the header row stays visible
    ImGui::TableSetupColumn("No.", fixed, digit * 6.0f);
    ImGui::TableSetupColumn("Time (s)", fixed, digit * 12.0f);
    ImGui::TableSetupColumn("From", fixed, digit * 8.0f);
    ImGui::TableSetupColumn("To", fixed, digit * 8.0f);
    ImGui::TableSetupColumn("Protocol", fixed, digit * 7.0f);
    ImGui::TableSetupColumn("Length", fixed, digit * 6.0f);
    ImGui::TableSetupColumn("Info");
    ImGui::TableSetupColumn("Outcome", fixed, digit * 14.0f);
    ImGui::TableHeadersRow();

    // Follow new frames only if the list was already at its end, so reading
    // older rows is not interrupted.
    const bool at_end = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();

    // The row to scroll to, once, when another panel asked for a frame. The
    // rows are indices in the record, in ascending order.
    std::optional<int> target;
    if (panel.scroll_to_selected && panel.selected_frame.has_value()) {
        const std::size_t wanted = panel.selected_frame.value_or(0);
        const auto found = std::ranges::lower_bound(panel.rows, wanted);
        if ((found != panel.rows.end()) && (*found == wanted)) {
            target = static_cast<int>(found - panel.rows.begin());
        }
    }
    panel.scroll_to_selected = false;

    // The clipper hands out only the rows that are visible, so a run with a
    // million frames costs no more to show than one with ten: only those
    // rows are dissected.
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(panel.rows.size()));
    if (target.has_value()) {
        // Hand out the target row too, even if it is out of sight, so it can
        // be scrolled to.
        clipper.IncludeItemByIndex(target.value_or(0));
    }
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const std::size_t index = panel.rows[static_cast<std::size_t>(row)];
            const Transmission& transmission = record[index];
            const bool selected = (panel.selected_frame == index);
            const FrameSummary summary =
                selected ? panel.dissection.summary : dissect_frame(transmission.frame).summary;
            const std::optional<DeviceId> to = receiver(run.simulation, transmission);

            // A dropped frame's row is drawn in red, and says why when hovered.
            const bool dropped = (transmission.outcome != TransmissionOutcome::Delivered);
            ImGui::TableNextRow();
            if (dropped) {
                ImGui::PushStyleColor(ImGuiCol_Text, DroppedTextColor);
            }
            ImGui::TableNextColumn();
            const std::string number = std::to_string(frame_number(transmission));
            if (ImGui::Selectable(number.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns)) {
                select_frame(panel, record, index, canvas);
            }
            if (dropped) {
                ImGui::SetItemTooltip("%s", drop_reason(run.simulation, transmission).c_str());
            } else if (ImGui::IsItemHovered()) {
                if (const std::string why = frame_reason(run.simulation, transmission);
                    !why.empty()) {
                    ImGui::SetTooltip("%s", why.c_str());
                }
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(format_seconds(transmission.start_time).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(device_name(doc, transmission.sender));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(to.has_value() ? device_name(doc, *to) : "-");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(summary.protocol.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(std::to_string(transmission.frame.size()).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(summary.info.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(outcome_text(transmission, now));
            if (dropped) {
                ImGui::PopStyleColor();
            }
            if (target == row) {
                ImGui::SetScrollHereY(0.5f);
            }
        }
    }
    if ((panel.rows.size() > panel.rows_seen) && at_end && !target.has_value()) {
        ImGui::SetScrollHereY(1.0f);
    }
    panel.rows_seen = panel.rows.size();
    ImGui::EndTable();
}

// The field tree, from the flat list of nodes: a node's children are the
// nodes after it that are deeper (see dissect.hpp). `open` holds the depths
// of the nodes whose children are being drawn, to close them (TreePop) when
// a node as shallow comes.
void draw_field_tree(FramesPanelState& panel) {
    const Dissection& dissection = panel.dissection;
    std::vector<std::uint32_t> open;
    std::size_t index = 0;
    while (index < dissection.nodes.size()) {
        const DissectionNode& node = dissection.nodes[index];
        while (!open.empty() && (open.back() >= node.depth)) {
            ImGui::TreePop();
            open.pop_back();
        }
        const std::size_t end = subtree_end(dissection, index);
        const bool has_children = (end > index + 1);
        const bool selected = (panel.selected_node == index);

        // ImGui's flags are plain int enums, combined with |: that is its API.
        // NOLINTBEGIN(bugprone-signed-bitwise)
        ImGuiTreeNodeFlags flags =
            ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
            ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
        if (!has_children) {
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        }
        if (selected) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        // NOLINTEND(bugprone-signed-bitwise)

        // A byte click may select a field inside a closed layer: open it.
        if (panel.reveal_node && panel.selected_node.has_value() && has_children &&
            in_subtree(dissection, index, *panel.selected_node)) {
            ImGui::SetNextItemOpen(true);
        }
        // A problem is drawn in red, and inspector_line() says it in words.
        const bool problem = node.problem.has_value();
        if (problem) {
            ImGui::PushStyleColor(ImGuiCol_Text, ErrorColor);
        }
        const std::string id = std::to_string(index);
        const std::string line = inspector_line(node);
        const bool is_open = ImGui::TreeNodeEx(id.c_str(), flags, "%s", line.c_str());
        if (problem) {
            ImGui::PopStyleColor();
        }
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            panel.selected_node = index;
        }
        if (selected && panel.reveal_node) {
            ImGui::SetScrollHereY(0.5f);
            panel.reveal_node = false;
        }

        if (has_children && is_open) {
            open.push_back(node.depth);
            index = index + 1;
        } else {
            index = end; // a leaf, or a closed node: skip its children
        }
    }
    while (!open.empty()) {
        ImGui::TreePop();
        open.pop_back();
    }
}

// Fills the background of `count` characters starting at `character`.
void fill_characters(ImDrawList& draw_list, ImVec2 line_start, float char_width, float line_height,
                     std::size_t character, std::size_t count, ImU32 color) {
    const ImVec2 top_left{line_start.x + (static_cast<float>(character) * char_width),
                          line_start.y};
    const ImVec2 bottom_right{top_left.x + (static_cast<float>(count) * char_width),
                              line_start.y + line_height};
    draw_list.AddRectFilled(top_left, bottom_right, color);
}

// Marks one byte of a line in both halves. When the next byte is marked too,
// the space between them is filled, so a field reads as one block.
void mark_byte(ImDrawList& draw_list, ImVec2 line_start, float char_width, float line_height,
               std::size_t column, bool next_marked, ImU32 color) {
    const std::size_t hex = hex_column(column);
    const std::size_t ascii = ascii_column(column);
    const bool joined = next_marked && (column + 1 < BytesPerLine);
    const std::size_t hex_count = joined ? (hex_column(column + 1) - hex) : 2;
    const std::size_t ascii_count = joined ? (ascii_column(column + 1) - ascii) : 1;
    fill_characters(draw_list, line_start, char_width, line_height, hex, hex_count, color);
    fill_characters(draw_list, line_start, char_width, line_height, ascii, ascii_count, color);
}

// The byte view: offset, hexadecimal, characters. The selected field's bytes
// are highlighted; a click on a byte selects its field.
void draw_byte_view(FramesPanelState& panel, std::span<const std::uint8_t> frame) {
    const float char_width = character_width();
    const float line_height = ImGui::GetTextLineHeight();
    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    const ImU32 selected_color = ImGui::ColorConvertFloat4ToU32(SelectedBytesColor);
    const ImU32 hovered_color = ImGui::ColorConvertFloat4ToU32(HoveredByteColor);

    // The selected field's bytes: [first, last).
    std::size_t first = 0;
    std::size_t last = 0;
    if (panel.selected_node.has_value()) {
        const DissectionNode& node = panel.dissection.nodes[*panel.selected_node];
        first = node.offset;
        last = node.offset + node.length;
    }
    const auto marked = [first, last](std::size_t byte) { return byte >= first && byte < last; };

    const bool window_hovered = ImGui::IsWindowHovered();
    const ImVec2 mouse = ImGui::GetMousePos();
    std::optional<std::size_t> hovered_byte;

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(byte_view_line_count(frame.size())));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const auto line = static_cast<std::size_t>(row);
            const ImVec2 start = ImGui::GetCursorScreenPos();
            const std::size_t line_first = line * BytesPerLine;
            const std::size_t line_bytes = std::min(BytesPerLine, frame.size() - line_first);

            // Which byte of this line, if any, is under the mouse.
            if (window_hovered && (mouse.y >= start.y) && (mouse.y < start.y + line_height) &&
                (mouse.x >= start.x)) {
                const auto character =
                    static_cast<std::size_t>(std::floor((mouse.x - start.x) / char_width));
                const std::optional<std::size_t> column = column_at_character(character);
                if (column.has_value() && (*column < line_bytes)) {
                    hovered_byte = line_first + *column;
                }
            }

            for (std::size_t column = 0; column < line_bytes; ++column) {
                const std::size_t byte = line_first + column;
                if (marked(byte)) {
                    mark_byte(draw_list, start, char_width, line_height, column,
                              marked(byte + 1) && (column + 1 < line_bytes), selected_color);
                } else if (hovered_byte == byte) {
                    mark_byte(draw_list, start, char_width, line_height, column, false,
                              hovered_color);
                }
            }
            ImGui::TextUnformatted(byte_view_line(frame, line).c_str());
        }
    }

    if (!hovered_byte.has_value()) {
        return;
    }
    const std::optional<std::size_t> node = node_at_byte(panel.dissection, *hovered_byte);
    if (node.has_value()) {
        // Says which field a byte belongs to before it is clicked.
        ImGui::SetTooltip("Byte %zu: %s", *hovered_byte,
                          panel.dissection.nodes[*node].label.c_str());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            panel.selected_node = node;
            panel.reveal_node = true;
        }
    }
}

// "Frame 3: 98 bytes, PC-1 to PC-2, sent at 0.000001234 s, delivered"
std::string frame_heading(const design::Document& doc, const RunSession& run,
                          const Transmission& transmission) {
    const std::optional<DeviceId> to = receiver(run.simulation, transmission);
    std::string text = "Frame " + std::to_string(frame_number(transmission)) + ": " +
                       std::to_string(transmission.frame.size()) + " bytes, " +
                       device_name(doc, transmission.sender);
    if (to.has_value()) {
        text += " to ";
        text += device_name(doc, *to);
    }
    text += ", sent at ";
    text += format_seconds(transmission.start_time);
    text += " s, ";
    text += outcome_text(transmission, current_time(run.simulation));
    return text;
}

void draw_inspector(const design::Document& doc, const RunSession& run, FramesPanelState& panel,
                    ImFont* monospace) {
    const std::span<const Transmission> record = transmissions(run.simulation);
    if (!panel.selected_frame.has_value() || (*panel.selected_frame >= record.size())) {
        hint_text("Select a frame to read its fields and bytes. Click a field to see its "
                  "bytes, or a byte to find its field.");
        return;
    }
    const Transmission& transmission = record[*panel.selected_frame];
    ImGui::TextUnformatted(frame_heading(doc, run, transmission).c_str());
    // For a dropped frame: where and why.
    if (const std::string reason = drop_reason(run.simulation, transmission); !reason.empty()) {
        ImGui::TextColored(DroppedTextColor, "%s", reason.c_str());
    }
    // For a frame a switch sent: why it went this way.
    if (const std::string reason = frame_reason(run.simulation, transmission); !reason.empty()) {
        ImGui::TextColored(frame_kind(run.simulation, transmission) == FrameKind::Flooded
                               ? FloodedTextColor
                               : ReasonTextColor,
                           "%s", reason.c_str());
    }

    // The bytes get the width of their longest line; the tree the rest.
    if (monospace != nullptr) {
        ImGui::PushFont(monospace, monospace->LegacySize);
    }
    const float char_width = character_width();
    if (monospace != nullptr) {
        ImGui::PopFont();
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float available = ImGui::GetContentRegionAvail().x;
    const float bytes_width =
        (char_width * ByteViewCharacters) + style.ScrollbarSize + (2.0f * style.WindowPadding.x);
    const float tree_width =
        std::max(available - bytes_width - style.ItemSpacing.x, available * MinTreeShare);

    const ImGuiChildFlags borders = ImGuiChildFlags_Borders;
    if (ImGui::BeginChild("fields", ImVec2{tree_width, 0.0f}, borders,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
        draw_field_tree(panel);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("bytes", ImVec2{0.0f, 0.0f}, borders,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
        if (monospace != nullptr) {
            ImGui::PushFont(monospace, monospace->LegacySize);
        }
        draw_byte_view(panel, transmission.frame);
        if (monospace != nullptr) {
            ImGui::PopFont();
        }
    }
    ImGui::EndChild();
}

} // namespace

void draw_frames_panel(const char* title, const design::Document& doc,
                       const std::optional<RunSession>& run, FramesPanelState& panel,
                       CanvasState& canvas, ImFont* monospace) {
    if (!run) {
        // A new run starts with an empty list and nothing selected.
        panel = FramesPanelState{};
    } else {
        const std::span<const Transmission> record = transmissions(run->simulation);
        update_rows(panel, record);
        if (panel.show_frame.has_value()) {
            const std::size_t index = panel.show_frame.value_or(0);
            panel.show_frame.reset();
            if (index < record.size()) {
                if (!shown(panel, record[index])) {
                    // Hidden by the link filter: show every frame again.
                    set_link_filter(panel, std::nullopt);
                    update_rows(panel, record);
                }
                choose_frame(panel, record, index);
                panel.scroll_to_selected = true;
            }
        }
    }
    if (!ImGui::Begin(title)) {
        ImGui::End();
        return;
    }
    if (!run) {
        hint_text("Press Run, then ping or send a test frame: every frame sent appears here. "
                  "Select one to look inside it, field by field and byte by byte.");
        ImGui::End();
        return;
    }

    draw_link_filter(doc, panel, canvas);
    const float row_height = ImGui::GetFrameHeightWithSpacing();
    const float list_height =
        std::max(ImGui::GetContentRegionAvail().y * ListShare, row_height * (MinListRows + 1.0f));
    draw_frame_list(doc, *run, panel, canvas, list_height);
    draw_inspector(doc, *run, panel, monospace);
    ImGui::End();
}

} // namespace netsim::designer
