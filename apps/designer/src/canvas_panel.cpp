#include "canvas_panel.hpp"

#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/simulation.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "cable_tool.hpp"
#include "canvas_view.hpp"
#include "queues.hpp"
#include "run_session.hpp"

namespace netsim::designer {

namespace {

using engine::math::Vec2;

// Grid lines every GridSpacing world units; devices snap to them. When zoomed
// out so far that lines would be closer than MinGridPixels on screen, every
// fifth line is drawn instead (repeatedly), so the grid never becomes a smear.
constexpr float GridSpacing = 20.0f;
constexpr float MinGridPixels = 8.0f;
constexpr float GridCoarsening = 5.0f;

// Sizes in world units: they grow and shrink with the zoom.
constexpr float NameFontSize = 16.0f;
constexpr float AddressFontSize = 13.0f;
constexpr float AddressGap = 3.0f; // between a host's box and its address
constexpr float HostRounding = 6.0f;
constexpr float SwitchRounding = 3.0f;
constexpr int RouterSegments = 40; // the straight sides a router's circle is made of
constexpr float LinkThickness = 2.0f;
// A port's name sits beside its cable, this far from the cable and the device's edge.
constexpr float PortFontSize = 12.0f;
constexpr float PortLabelGap = 2.0f;
// A frame on a cable (FrameWidth x FrameHeight) with its number next to it.
constexpr float FrameRounding = 3.0f;
constexpr float FrameFontSize = 13.0f;

// A click this close to a link selects it, in screen pixels: a thin line must
// stay easy to hit at any zoom.
constexpr float LinkPickPixels = 6.0f;

// One wheel notch multiplies or divides the zoom by this.
constexpr float ZoomStep = 1.15f;

// Colors, as RGBA from 0 to 1.
constexpr ImVec4 BackgroundColor{0.13f, 0.14f, 0.16f, 1.0f};
constexpr ImVec4 GridColor{0.20f, 0.21f, 0.24f, 1.0f};
constexpr ImVec4 LinkColor{0.62f, 0.66f, 0.72f, 1.0f};
constexpr ImVec4 HostFillColor{0.22f, 0.32f, 0.46f, 1.0f};
constexpr ImVec4 HostBorderColor{0.45f, 0.58f, 0.75f, 1.0f};
// Switches in green-grey, so they never look like hosts even in a crowd.
constexpr ImVec4 SwitchFillColor{0.18f, 0.33f, 0.30f, 1.0f};
constexpr ImVec4 SwitchBorderColor{0.42f, 0.68f, 0.60f, 1.0f};
// Routers in purple, apart from both.
constexpr ImVec4 RouterFillColor{0.34f, 0.24f, 0.45f, 1.0f};
constexpr ImVec4 RouterBorderColor{0.68f, 0.54f, 0.85f, 1.0f};
constexpr ImVec4 PortUsedColor{0.62f, 0.86f, 0.72f, 1.0f};
constexpr ImVec4 PortFreeColor{0.42f, 0.58f, 0.54f, 1.0f};
constexpr ImVec4 PortLabelColor{0.75f, 0.90f, 0.82f, 1.0f};
constexpr ImVec4 TextColor{0.95f, 0.95f, 0.95f, 1.0f};
constexpr ImVec4 AddressColor{0.70f, 0.76f, 0.84f, 1.0f};
constexpr ImVec4 HoverColor{0.85f, 0.88f, 0.95f, 1.0f};
constexpr ImVec4 SelectionColor{1.00f, 0.75f, 0.25f, 1.0f};
constexpr ImVec4 CableColor{0.40f, 0.85f, 0.50f, 1.0f};
constexpr ImVec4 FrameColor{0.35f, 0.80f, 0.95f, 1.0f};
// A frame a switch flooded: orange, against the cyan of the others.
constexpr ImVec4 FloodedFrameColor{1.00f, 0.62f, 0.30f, 1.0f};
constexpr ImVec4 FrameBorderColor{0.05f, 0.20f, 0.30f, 1.0f};
constexpr ImVec4 RunNoticeColor{0.95f, 0.80f, 0.35f, 1.0f};
// A queue's bar: amber while it has room, red once it is full; and the mark
// of a frame dropped there.
constexpr ImVec4 QueueBackColor{0.10f, 0.10f, 0.12f, 1.0f};
constexpr ImVec4 QueueFillColor{0.95f, 0.75f, 0.30f, 1.0f};
constexpr ImVec4 QueueFullColor{1.00f, 0.38f, 0.32f, 1.0f};
constexpr ImVec4 QueueBorderColor{0.80f, 0.82f, 0.86f, 1.0f};
constexpr ImVec4 DroppedColor{1.00f, 0.30f, 0.28f, 1.0f};
constexpr float QueueFontSize = 12.0f;
constexpr float DropMarkSize = 10.0f; // the side of the cross, in world units
constexpr float DropMarkGap = 4.0f;   // between the bar and the cross

ImU32 to_u32(const ImVec4& color) {
    return ImGui::ColorConvertFloat4ToU32(color);
}

ImVec2 to_imvec(Vec2 point) {
    return ImVec2{point.x, point.y};
}

// Where the canvas is on the screen, and the camera looking at the world.
// The camera works in view coordinates ((0, 0) at the canvas's corner), so
// ImGui's screen coordinates are the view coordinates plus origin.
struct Canvas {
    Vec2 origin{0.0f, 0.0f};
    Vec2 size{0.0f, 0.0f};
    engine::render::Camera2D camera{};
};

ImVec2 to_screen(const Canvas& canvas, Vec2 world) {
    return to_imvec(canvas.origin + engine::render::world_to_screen(canvas.camera, world));
}

// The device's name, or "?" if it is gone.
std::string device_name(const design::Document& doc, DeviceId device) {
    const DeviceConfig* config = design::find_device(doc, device);
    return (config != nullptr) ? config->name : std::string{"?"};
}

void set_status(StatusMessage& status, std::string text) {
    status = StatusMessage{.text = std::move(text), .is_error = false};
}

void set_error(StatusMessage& status, std::string text) {
    status = StatusMessage{.text = std::move(text), .is_error = true};
}

// --- Toolbar -----------------------------------------------------------------

// A small colored square followed by a word, for the run's legend, on the
// same line as what came before it unless it does not fit there.
void legend_entry(const ImVec4& color, const char* text) {
    const float side = ImGui::GetTextLineHeight() * 0.8f;
    const float width = side + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(text).x;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) {
        ImGui::NewLine();
    }
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float top = corner.y + ((ImGui::GetTextLineHeight() - side) / 2.0f);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{corner.x, top},
                                              ImVec2{corner.x + side, top + side}, to_u32(color));
    ImGui::Dummy(ImVec2{side, ImGui::GetTextLineHeight()});
    ImGui::SameLine();
    ImGui::TextUnformatted(text);
}

void draw_toolbar(CanvasState& state, bool editing) {
    const Tool before = state.tool;
    // During a run the design cannot change (ADR-0009): the tools are shown,
    // greyed out.
    ImGui::BeginDisabled(!editing);
    if (ImGui::RadioButton("Select", state.tool == Tool::Select)) {
        state.tool = Tool::Select;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Host", state.tool == Tool::Host)) {
        state.tool = Tool::Host;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Switch", state.tool == Tool::Switch)) {
        state.tool = Tool::Switch;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Router", state.tool == Tool::Router)) {
        state.tool = Tool::Router;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Cable", state.tool == Tool::Cable)) {
        state.tool = Tool::Cable;
    }
    ImGui::EndDisabled();
    if (state.tool != before) {
        // A half-made cable does not survive a change of tool.
        cancel_cable(state.cable);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("|  Zoom %ld%%", std::lround(state.camera.zoom * 100.0f));
    if (!editing) {
        ImGui::SameLine();
        ImGui::TextColored(RunNoticeColor, "|  Run mode: stop the run to edit.");
        // What the colors on the cables mean. Each entry goes to the next
        // line when the panel is too narrow for it.
        legend_entry(FrameColor, "frame");
        legend_entry(FloodedFrameColor, "flooded");
        ImGui::SetItemTooltip("A switch flooded it: the destination was broadcast, multicast or\n"
                              "not in its table, so it sent a copy out of every other port.\n"
                              "Hover a frame on a cable to see why it is there.");
        legend_entry(QueueFillColor, "queue");
        ImGui::SetItemTooltip("Frames waiting for the sender to be free, beside the cable near\n"
                              "the end that sends them: waiting / room. Red when full: the\n"
                              "next frame that finds the sender busy is dropped.");
        legend_entry(DroppedColor, "dropped");
        ImGui::SetItemTooltip("A queue was full and dropped a frame (packet loss).\n"
                              "Select the cable to see how many each end dropped.");
    }
}

// --- Input -------------------------------------------------------------------

// "PC-1 eth0", "SW-1 port3".
std::string end_name(const design::Document& doc, const LinkEndpoint& end) {
    const DeviceConfig* device = design::find_device(doc, end.device);
    if ((device == nullptr) || (end.interface_index >= device->interfaces.size())) {
        return "?";
    }
    return device->name + " " + device->interfaces[end.interface_index].name;
}

// What a step of the Cable tool says in the status bar.
void report_cable(const design::Document& doc, CanvasState& state, const CableOutcome& outcome,
                  StatusMessage& status) {
    switch (outcome.step) {
        case CableStep::Waiting: {
            const std::string from = end_name(doc, state.cable.start.value_or(LinkEndpoint{}));
            set_status(status, "Cable from " + from +
                                   ": click the device to connect it to (Escape cancels)");
            return;
        }
        case CableStep::ChoosingPort: {
            state.open_port_menu = true;
            const PortMenu menu = state.cable.menu.value_or(PortMenu{});
            const DeviceConfig* device = design::find_device(doc, menu.device);
            const bool router = (device != nullptr) && (device->kind == DeviceKind::Router);
            set_status(status, std::string{"Choose the "} + (router ? "interface" : "port") +
                                   " of " + device_name(doc, menu.device) + " (Escape cancels)");
            return;
        }
        case CableStep::Connected: {
            state.selection = link_item(outcome.link);
            const LinkConfig* link = design::find_link(doc, outcome.link);
            if (link != nullptr) {
                set_status(status,
                           "Connected " + end_name(doc, link->a) + " to " + end_name(doc, link->b));
            }
            return;
        }
        case CableStep::Failed:
            // For example: "cannot connect "PC-1": its only interface already has a cable; remove
            // the cable first".
            set_error(status, outcome.error);
            return;
    }
}

void handle_cable_click(design::Document& doc, CanvasState& state, const Item& hit,
                        StatusMessage& status) {
    if (hit.kind != ItemKind::Device) {
        // A click on empty space or on a link cancels the cable.
        if (is_drafting(state.cable)) {
            cancel_cable(state.cable);
            set_status(status, "Cable cancelled");
        }
        return;
    }
    const CableOutcome outcome = click_device(doc, state.cable, hit.device);
    report_cable(doc, state, outcome, status);
}

// The menu of free ports, while one is open: a popup at the mouse. Closing it
// without a choice (Escape, a click elsewhere) cancels the cable.
void draw_port_menu(design::Document& doc, CanvasState& state, StatusMessage& status) {
    constexpr const char* PortMenuPopup = "port_menu";
    if (state.open_port_menu) {
        ImGui::OpenPopup(PortMenuPopup);
        state.open_port_menu = false;
    }
    if (!state.cable.menu.has_value()) {
        return;
    }
    if (!ImGui::BeginPopup(PortMenuPopup)) {
        cancel_cable(state.cable);
        set_status(status, "Cable cancelled");
        return;
    }
    const PortMenu menu = *state.cable.menu;
    const DeviceConfig* device = design::find_device(doc, menu.device);
    const bool router = (device != nullptr) && (device->kind == DeviceKind::Router);
    ImGui::TextDisabled("%s of %s", router ? "Interface" : "Port",
                        (device != nullptr) ? device->name.c_str() : "?");
    ImGui::Separator();
    std::optional<std::uint32_t> chosen;
    for (const std::uint32_t index : menu.free) {
        const bool known = (device != nullptr) && (index < device->interfaces.size());
        std::string label = known ? device->interfaces[index].name : std::to_string(index);
        // A router's interfaces are told apart by their subnets.
        if (known && device->interfaces[index].ipv4.has_value()) {
            label += "  " + to_string(device->interfaces[index].ipv4.value_or(Ipv4Prefix{}));
        }
        if (ImGui::Selectable(label.c_str())) {
            chosen = index;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
        cancel_cable(state.cable);
        set_status(status, "Cable cancelled");
    } else if (chosen.has_value()) {
        const CableOutcome outcome = choose_port(doc, state.cable, *chosen);
        report_cable(doc, state, outcome, status);
    }
    ImGui::EndPopup();
}

// A left click on the canvas (not a pan), according to the tool. While not
// editing (a run), a click only selects.
void handle_left_click(design::Document& doc, CanvasState& state, Vec2 mouse_world,
                       float link_tolerance, bool editing, StatusMessage& status) {
    if (!editing) {
        state.selection = hit_test(doc, mouse_world, link_tolerance);
        return;
    }
    switch (state.tool) {
        case Tool::Select: {
            state.selection = hit_test(doc, mouse_world, link_tolerance);
            if (state.selection.kind == ItemKind::Device) {
                const auto position = doc.positions.find(state.selection.device);
                if (position != doc.positions.end()) {
                    state.drag = Drag::MoveDevice;
                    state.dragged_device = state.selection.device;
                    state.drag_offset = to_vec2(position->second) - mouse_world;
                }
            }
            break;
        }
        case Tool::Host: {
            const DeviceId host =
                design::add_host(doc, to_position(snap_to_grid(mouse_world, GridSpacing)));
            state.selection = device_item(host);
            set_status(status, "Added " + device_name(doc, host));
            break;
        }
        case Tool::Switch: {
            const DeviceId added =
                design::add_switch(doc, to_position(snap_to_grid(mouse_world, GridSpacing)));
            state.selection = device_item(added);
            set_status(status, "Added " + device_name(doc, added) +
                                   ": connect hosts to it with the Cable tool");
            break;
        }
        case Tool::Router: {
            const DeviceId added =
                design::add_router(doc, to_position(snap_to_grid(mouse_world, GridSpacing)));
            state.selection = device_item(added);
            set_status(status, "Added " + device_name(doc, added) +
                                   ": cable it, then give its interfaces addresses");
            break;
        }
        case Tool::Cable:
            handle_cable_click(doc, state, hit_test(doc, mouse_world, link_tolerance), status);
            break;
    }
}

void delete_selection(design::Document& doc, CanvasState& state, StatusMessage& status) {
    const Item selection = state.selection;
    state.selection = Item{};
    switch (selection.kind) {
        case ItemKind::None:
            return;
        case ItemKind::Device: {
            const std::string name = device_name(doc, selection.device);
            if (const Result<void> removed = design::remove_device(doc, selection.device);
                !removed) {
                set_error(status, removed.error().message);
                return;
            }
            if (draft_device(state.cable) == selection.device) {
                cancel_cable(state.cable);
            }
            set_status(status, "Removed " + name);
            return;
        }
        case ItemKind::Link: {
            if (const Result<void> removed = design::remove_link(doc, selection.link); !removed) {
                set_error(status, removed.error().message);
                return;
            }
            set_status(status, "Removed the cable");
            return;
        }
    }
}

// Escape undoes one step of "being in the middle of something": first a
// half-made cable, then the Host, Switch, Router or Cable tool, then the selection.
void handle_escape(CanvasState& state, StatusMessage& status) {
    if (is_drafting(state.cable)) {
        cancel_cable(state.cable);
        set_status(status, "Cable cancelled");
    } else if (state.tool != Tool::Select) {
        state.tool = Tool::Select;
    } else {
        state.selection = Item{};
    }
}

void handle_input(design::Document& doc, CanvasState& state, const Canvas& canvas, bool editing,
                  bool keyboard_free, StatusMessage& status) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const Vec2 mouse_view = Vec2{io.MousePos.x, io.MousePos.y} - canvas.origin;

    // Wheel: zoom around the mouse.
    if (hovered && (io.MouseWheel != 0.0f)) {
        state.camera = zoom_at(state.camera, mouse_view,
                               state.camera.zoom * std::pow(ZoomStep, io.MouseWheel));
    }
    const Vec2 mouse_world = engine::render::screen_to_world(state.camera, mouse_view);
    const float link_tolerance = LinkPickPixels / state.camera.zoom;

    // A press starts a pan, a selection, a new host or half a cable.
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
        state.drag = Drag::Pan;
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (ImGui::IsKeyDown(ImGuiKey_Space)) {
            state.drag = Drag::Pan;
        } else {
            handle_left_click(doc, state, mouse_world, link_tolerance, editing, status);
        }
    }

    // While the button is held: keep panning or moving.
    if (!active) {
        state.drag = Drag::None;
    } else if (state.drag == Drag::Pan) {
        // The world moves with the mouse: a pixel of mouse movement is
        // 1 / zoom world units.
        const Vec2 delta{io.MouseDelta.x, io.MouseDelta.y};
        state.camera.position = state.camera.position - (delta / state.camera.zoom);
    } else if (state.drag == Drag::MoveDevice) {
        const Vec2 target = snap_to_grid(mouse_world + state.drag_offset, GridSpacing);
        const auto current = doc.positions.find(state.dragged_device);
        // Only a real change becomes an operation, not every frame of the drag.
        if ((current != doc.positions.end()) && !(to_vec2(current->second) == target)) {
            if (const Result<void> moved =
                    design::move_device(doc, state.dragged_device, to_position(target));
                !moved) {
                set_error(status, moved.error().message);
                state.drag = Drag::None;
            }
        }
    }

    // Shortcuts, only when this panel has focus and no widget uses the keys.
    if (keyboard_free && ImGui::IsWindowFocused()) {
        if (editing && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            delete_selection(doc, state, status);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            if (editing) {
                handle_escape(state, status);
            } else {
                state.selection = Item{};
            }
        }
    }
}

// --- Drawing -----------------------------------------------------------------

void draw_grid(ImDrawList& draw_list, const Canvas& canvas) {
    const float zoom = canvas.camera.zoom;
    float step = GridSpacing;
    while (step * zoom < MinGridPixels) {
        step *= GridCoarsening;
    }
    // The visible part of the world, and the first and last line inside it.
    // Integer counters: adding step to a float again and again drifts.
    const Vec2 world_min = canvas.camera.position;
    const Vec2 world_max = canvas.camera.position + (canvas.size / zoom);
    const auto first_x = static_cast<std::int64_t>(std::floor(world_min.x / step));
    const auto last_x = static_cast<std::int64_t>(std::ceil(world_max.x / step));
    const auto first_y = static_cast<std::int64_t>(std::floor(world_min.y / step));
    const auto last_y = static_cast<std::int64_t>(std::ceil(world_max.y / step));
    const ImU32 color = to_u32(GridColor);
    for (std::int64_t i = first_x; i <= last_x; ++i) {
        const float x = static_cast<float>(i) * step;
        draw_list.AddLine(to_screen(canvas, {x, world_min.y}), to_screen(canvas, {x, world_max.y}),
                          color);
    }
    for (std::int64_t i = first_y; i <= last_y; ++i) {
        const float y = static_cast<float>(i) * step;
        draw_list.AddLine(to_screen(canvas, {world_min.x, y}), to_screen(canvas, {world_max.x, y}),
                          color);
    }
}

// The center of a device in the world, and its outline. Empty when
// the device or its position is gone.
struct Placed {
    Vec2 center{0.0f, 0.0f};
    Shape shape{};
    const DeviceConfig* device = nullptr;
};

std::optional<Placed> placed(const design::Document& doc, DeviceId id) {
    const DeviceConfig* device = design::find_device(doc, id);
    const auto position = doc.positions.find(id);
    if ((device == nullptr) || (position == doc.positions.end())) {
        return std::nullopt;
    }
    return Placed{
        .center = to_vec2(position->second),
        .shape = device_shape(device->kind),
        .device = device,
    };
}

// Text of font_size (world units, zoomed) centered on a world point.
void centered_text(ImDrawList& draw_list, const Canvas& canvas, Vec2 world, float font_size,
                   const ImVec4& color, const std::string& text) {
    ImFont* font = ImGui::GetFont();
    const float size = font_size * canvas.camera.zoom;
    const ImVec2 extent =
        font->CalcTextSizeA(size, std::numeric_limits<float>::max(), 0.0f, text.c_str());
    const ImVec2 middle = to_screen(canvas, world);
    draw_list.AddText(font, size,
                      ImVec2{middle.x - (extent.x / 2.0f), middle.y - (extent.y / 2.0f)},
                      to_u32(color), text.c_str());
}

// The name of the port or interface a cable end uses, next to the switch or
// router, on the cable.
// Hosts have a single interface: their ends are not labelled.
void draw_port_label(ImDrawList& draw_list, const Canvas& canvas, const Placed& end,
                     std::uint32_t interface_index, Vec2 other_end) {
    if ((end.device->kind == DeviceKind::Host) ||
        (interface_index >= end.device->interfaces.size())) {
        return;
    }
    const std::string& name = end.device->interfaces[interface_index].name;
    // The text's size in world units: the font is measured unzoomed.
    const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(
        PortFontSize, std::numeric_limits<float>::max(), 0.0f, name.c_str());
    const Vec2 at = port_label_position(end.center, end.shape, other_end, Vec2{extent.x, extent.y},
                                        PortLabelGap);
    centered_text(draw_list, canvas, at, PortFontSize, PortLabelColor, name);
}

void draw_links(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                const CanvasState& state, const Item& hovered) {
    const float zoom = canvas.camera.zoom;
    for (const LinkConfig& link : doc.network.links) {
        const std::optional<Placed> a = placed(doc, link.a.device);
        const std::optional<Placed> b = placed(doc, link.b.device);
        if (!a.has_value() || !b.has_value()) {
            continue;
        }
        const Item item = link_item(link.id);
        ImVec4 color = LinkColor;
        float thickness = LinkThickness * zoom;
        if (state.selection == item) {
            color = SelectionColor;
            thickness *= 2.0f;
        } else if (hovered == item) {
            color = HoverColor;
        }
        draw_list.AddLine(to_screen(canvas, a->center), to_screen(canvas, b->center), to_u32(color),
                          std::max(thickness, 1.0f));
    }
}

// The port names go over the devices, so a label beside a crowded switch is
// never hidden under another device's box.
void draw_port_labels(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc) {
    for (const LinkConfig& link : doc.network.links) {
        const std::optional<Placed> a = placed(doc, link.a.device);
        const std::optional<Placed> b = placed(doc, link.b.device);
        if (!a.has_value() || !b.has_value()) {
            continue;
        }
        draw_port_label(draw_list, canvas, *a, link.a.interface_index, b->center);
        draw_port_label(draw_list, canvas, *b, link.b.interface_index, a->center);
    }
}

// A switch's row of ports: filled when a cable is plugged in, empty when not.
void draw_switch_ports(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                       const DeviceConfig& device, Vec2 center) {
    const std::size_t count = device.interfaces.size();
    for (std::size_t i = 0; i < count; ++i) {
        const PortSlot slot = switch_port_slot(center, count, i);
        const ImVec2 top_left = to_screen(canvas, slot.center - (slot.size * 0.5f));
        const ImVec2 bottom_right = to_screen(canvas, slot.center + (slot.size * 0.5f));
        const bool used = design::link_at(doc, device.id, static_cast<std::uint32_t>(i)) != nullptr;
        if (used) {
            draw_list.AddRectFilled(top_left, bottom_right, to_u32(PortUsedColor));
        } else {
            draw_list.AddRect(top_left, bottom_right, to_u32(PortFreeColor));
        }
    }
}

// --- Figures (#81) -------------------------------------------------------------
// Drawn with ImDrawList primitives (lines, rectangles, triangles) instead of
// images: they are made at the zoomed size every frame, so they are sharp from
// 25% to 400% with no texture to stretch, need no asset or license, and work
// the same on the web build.

constexpr ImVec4 FigureColor{0.93f, 0.95f, 0.98f, 0.92f};

// An arrow from `from` to `to` (screen points), with a triangular head.
void draw_arrow(ImDrawList& draw_list, ImVec2 from, ImVec2 to, ImU32 color, float thickness,
                float head) {
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float length = std::sqrt((dx * dx) + (dy * dy));
    if (length <= 0.0f) {
        return;
    }
    const ImVec2 along{dx / length, dy / length};
    const ImVec2 across{-along.y, along.x};
    const ImVec2 base{to.x - (along.x * head), to.y - (along.y * head)};
    draw_list.AddLine(from, base, color, thickness);
    draw_list.AddTriangleFilled(
        to, ImVec2{base.x + (across.x * head * 0.6f), base.y + (across.y * head * 0.6f)},
        ImVec2{base.x - (across.x * head * 0.6f), base.y - (across.y * head * 0.6f)}, color);
}

// A monitor on a stand.
void draw_computer_figure(ImDrawList& draw_list, ImVec2 min, ImVec2 max, ImU32 color, float line) {
    const float width = max.x - min.x;
    const float height = max.y - min.y;
    const float screen_bottom = min.y + (height * 0.72f);
    draw_list.AddRect(min, ImVec2{max.x, screen_bottom}, color, height * 0.08f, 0, line);
    draw_list.AddRectFilled(ImVec2{min.x + (line * 2.0f), min.y + (line * 2.0f)},
                            ImVec2{max.x - (line * 2.0f), screen_bottom - (line * 2.0f)},
                            (color & 0x00FFFFFFu) | 0x40000000u);
    const float middle = min.x + (width / 2.0f);
    draw_list.AddLine(ImVec2{middle, screen_bottom}, ImVec2{middle, max.y}, color, line);
    draw_list.AddLine(ImVec2{middle - (width * 0.22f), max.y},
                      ImVec2{middle + (width * 0.22f), max.y}, color, line * 1.5f);
}

// A flat box with an arrow each way: frames go in and out.
void draw_switch_figure(ImDrawList& draw_list, ImVec2 min, ImVec2 max, ImU32 color, float line) {
    const float height = max.y - min.y;
    draw_list.AddRect(min, max, color, height * 0.12f, 0, line);
    const float margin = height * 0.22f;
    const float head = height * 0.28f;
    const float upper = min.y + (height * 0.34f);
    const float lower = min.y + (height * 0.68f);
    draw_arrow(draw_list, ImVec2{min.x + margin, upper}, ImVec2{max.x - margin, upper}, color, line,
               head);
    draw_arrow(draw_list, ImVec2{max.x - margin, lower}, ImVec2{min.x + margin, lower}, color, line,
               head);
}

// Four arrows out from the middle: a router sends frames any way.
void draw_router_figure(ImDrawList& draw_list, ImVec2 min, ImVec2 max, ImU32 color, float line) {
    const ImVec2 middle{(min.x + max.x) / 2.0f, (min.y + max.y) / 2.0f};
    const float reach = (max.x - min.x) / 2.0f;
    const float head = reach * 0.5f;
    draw_arrow(draw_list, ImVec2{middle.x - (reach * 0.2f), middle.y},
               ImVec2{middle.x - reach, middle.y}, color, line, head);
    draw_arrow(draw_list, ImVec2{middle.x + (reach * 0.2f), middle.y},
               ImVec2{middle.x + reach, middle.y}, color, line, head);
    draw_arrow(draw_list, ImVec2{middle.x, middle.y - (reach * 0.2f)},
               ImVec2{middle.x, middle.y - reach}, color, line, head);
    draw_arrow(draw_list, ImVec2{middle.x, middle.y + (reach * 0.2f)},
               ImVec2{middle.x, middle.y + reach}, color, line, head);
}

void draw_figure(ImDrawList& draw_list, const Canvas& canvas, Figure figure,
                 const DeviceLayout& layout) {
    const Vec2 half = layout.figure_size * 0.5f;
    const ImVec2 min = to_screen(canvas, layout.figure_center - half);
    const ImVec2 max = to_screen(canvas, layout.figure_center + half);
    const ImU32 color = to_u32(FigureColor);
    const float line = std::max(1.5f * canvas.camera.zoom, 1.0f);
    switch (figure) {
        case Figure::Computer:
            draw_computer_figure(draw_list, min, max, color, line);
            break;
        case Figure::Switch:
            draw_switch_figure(draw_list, min, max, color, line);
            break;
        case Figure::Router:
            draw_router_figure(draw_list, min, max, color, line);
            break;
    }
}

void draw_devices(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                  const CanvasState& state, const Item& hovered) {
    const float zoom = canvas.camera.zoom;
    const std::optional<DeviceId> cable_device = draft_device(state.cable);
    // In the same order as hit_test expects: the last device ends up on top.
    for (const DeviceConfig& device : doc.network.devices) {
        const std::optional<Placed> box = placed(doc, device.id);
        if (!box.has_value()) {
            continue;
        }
        const bool is_switch = (device.kind == DeviceKind::Switch);
        const bool is_router = (device.kind == DeviceKind::Router);
        const Vec2 center = box->center;
        const Vec2 half_size = box->shape.size * 0.5f;
        const ImVec2 top_left = to_screen(canvas, center - half_size);
        const ImVec2 bottom_right = to_screen(canvas, center + half_size);
        const float rounding = (is_switch ? SwitchRounding : HostRounding) * zoom;
        const float radius = half_size.x * zoom; // of a router
        ImVec4 fill = is_switch ? SwitchFillColor : HostFillColor;
        ImVec4 border = is_switch ? SwitchBorderColor : HostBorderColor;
        if (is_router) {
            fill = RouterFillColor;
            border = RouterBorderColor;
        }

        const Item item = device_item(device.id);
        float thickness = 1.0f;
        if (cable_device == device.id) {
            border = CableColor;
            thickness = 3.0f;
        } else if (state.selection == item) {
            border = SelectionColor;
            thickness = 3.0f;
        } else if (hovered == item) {
            border = HoverColor;
            thickness = 2.0f;
        }
        if (is_router) {
            const ImVec2 middle = to_screen(canvas, center);
            draw_list.AddCircleFilled(middle, radius, to_u32(fill), RouterSegments);
            draw_list.AddCircle(middle, radius, to_u32(border), RouterSegments, thickness);
        } else {
            draw_list.AddRectFilled(top_left, bottom_right, to_u32(fill), rounding);
            draw_list.AddRect(top_left, bottom_right, to_u32(border), rounding, 0, thickness);
        }

        const DeviceLayout layout = device_layout(device.kind, center);
        draw_figure(draw_list, canvas, figure_for(device.kind), layout);

        // The name. Text is drawn at the zoomed size, so ImGui renders the
        // glyphs at that size and they stay sharp (dynamic fonts, ImGui
        // 1.92+), instead of stretching a small texture.
        centered_text(draw_list, canvas, layout.name_center, NameFontSize, TextColor, device.name);

        // Under the box: a host's address, a switch's port count. A router's
        // addresses, one per interface, are in the Properties panel.
        std::string caption;
        if (is_switch) {
            draw_switch_ports(draw_list, canvas, doc, device, center);
            caption = std::to_string(device.interfaces.size()) + " ports";
        } else if (!is_router && !device.interfaces.empty() &&
                   device.interfaces.front().ipv4.has_value()) {
            caption = to_string(device.interfaces.front().ipv4.value_or(Ipv4Prefix{}));
        }
        if (!caption.empty()) {
            ImFont* font = ImGui::GetFont();
            const float caption_size = AddressFontSize * zoom;
            const ImVec2 extent = font->CalcTextSizeA(
                caption_size, std::numeric_limits<float>::max(), 0.0f, caption.c_str());
            const ImVec2 screen_center = to_screen(canvas, center);
            const ImVec2 position{screen_center.x - (extent.x / 2.0f),
                                  bottom_right.y + (AddressGap * zoom)};
            draw_list.AddText(font, caption_size, position, to_u32(AddressColor), caption.c_str());
        }
    }
}

// The cable being made: from the first end to the mouse.
void draw_pending_cable(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                        const CanvasState& state) {
    if (!state.cable.start.has_value() || !ImGui::IsItemHovered()) {
        return;
    }
    const std::optional<Placed> start = placed(doc, state.cable.start->device);
    if (!start.has_value()) {
        return;
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    draw_list.AddLine(to_screen(canvas, start->center), mouse, to_u32(CableColor),
                      std::max(LinkThickness * canvas.camera.zoom, 1.0f));
}

// The center of the bar of the queue of one direction of a link, near its
// sending end. Empty when the link or one of its devices is gone.
std::optional<Vec2> queue_position(const design::Document& doc, LinkId link_id,
                                   Direction direction) {
    const LinkConfig* link = design::find_link(doc, link_id);
    if (link == nullptr) {
        return std::nullopt;
    }
    const bool a_to_b = (direction == Direction::AToB);
    const std::optional<Placed> from = placed(doc, a_to_b ? link->a.device : link->b.device);
    const std::optional<Placed> to = placed(doc, a_to_b ? link->b.device : link->a.device);
    if (!from.has_value() || !to.has_value()) {
        return std::nullopt;
    }
    return queue_bar_center(from->center, from->shape, to->center);
}

// The queues that hold frames, each a bar filled as far as it is full, with
// "waiting/room" over it; then a red cross, fading, beside each queue that
// dropped a frame a moment ago, with its count of drops.
void draw_queues(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                 const RunSession& run, std::span<const DropMark> drops) {
    const float zoom = canvas.camera.zoom;
    const Vec2 half{QueueBarWidth / 2.0f, QueueBarHeight / 2.0f};
    const std::vector<QueueView> views = queue_views(run.simulation);
    for (const QueueView& view : queues_to_draw(views)) {
        const std::optional<Vec2> center = queue_position(doc, view.link, view.direction);
        if (!center.has_value()) {
            continue;
        }
        const ImVec2 top_left = to_screen(canvas, *center - half);
        const ImVec2 bottom_right = to_screen(canvas, *center + half);
        draw_list.AddRectFilled(top_left, bottom_right, to_u32(QueueBackColor));
        const float filled_right = top_left.x + ((bottom_right.x - top_left.x) * queue_fill(view));
        draw_list.AddRectFilled(top_left, ImVec2{filled_right, bottom_right.y},
                                to_u32(queue_full(view) ? QueueFullColor : QueueFillColor));
        draw_list.AddRect(top_left, bottom_right, to_u32(QueueBorderColor));
        const Vec2 label{center->x, center->y - half.y - (QueueFontSize * 0.6f)};
        centered_text(draw_list, canvas, label, QueueFontSize, TextColor, queue_fill_text(view));
    }

    ImFont* font = ImGui::GetFont();
    const float thickness = std::max(2.0f * zoom, 1.0f);
    const Vec2 corner{DropMarkSize / 2.0f, DropMarkSize / 2.0f};
    for (const DropMark& mark : drops) {
        const float strength = drop_mark_strength(mark);
        if (strength <= 0.0f) {
            continue;
        }
        const std::optional<Vec2> center = queue_position(doc, mark.link, mark.direction);
        if (!center.has_value()) {
            continue;
        }
        ImVec4 faded = DroppedColor;
        faded.w = strength;
        const ImU32 color = to_u32(faded);
        const Vec2 cross{center->x + half.x + DropMarkGap + corner.x, center->y};
        draw_list.AddLine(to_screen(canvas, cross - corner), to_screen(canvas, cross + corner),
                          color, thickness);
        draw_list.AddLine(to_screen(canvas, Vec2{cross.x - corner.x, cross.y + corner.y}),
                          to_screen(canvas, Vec2{cross.x + corner.x, cross.y - corner.y}), color,
                          thickness);
        const std::string count = group_digits(mark.dropped) + " dropped";
        const ImVec2 text_at = to_screen(
            canvas, Vec2{cross.x + corner.x + DropMarkGap, cross.y - (QueueFontSize / 2.0f)});
        draw_list.AddText(font, QueueFontSize * zoom, text_at, color, count.c_str());
    }
}

// A frame on a cable, where it is drawn.
struct DrawnFrame {
    std::size_t transmission = 0; // index in the record
    Vec2 center{0.0f, 0.0f};
};

// Every frame on a cable at the run's current time, over the cables and the
// devices, each with its number (as in the Frames panel) next to it. Frames a
// switch flooded have their own color. Returns where each was drawn, for the
// hover.
std::vector<DrawnFrame> draw_frames(ImDrawList& draw_list, const Canvas& canvas,
                                    const design::Document& doc, const RunSession& run) {
    const float zoom = canvas.camera.zoom;
    const Vec2 half_size{FrameWidth / 2.0f, FrameHeight / 2.0f};
    ImFont* font = ImGui::GetFont();
    std::vector<DrawnFrame> drawn;
    for (const FrameInFlight& frame : frames_in_flight(run)) {
        // The run's copy of the network has the same links as the document:
        // the design cannot change during a run.
        const LinkConfig* link = design::find_link(doc, frame.link);
        if (link == nullptr) {
            continue;
        }
        const bool a_to_b = (frame.direction == Direction::AToB);
        const std::optional<Placed> from = placed(doc, a_to_b ? link->a.device : link->b.device);
        const std::optional<Placed> to = placed(doc, a_to_b ? link->b.device : link->a.device);
        if (!from.has_value() || !to.has_value()) {
            continue;
        }
        const Vec2 center =
            frame_position(from->center, from->shape, to->center, to->shape, frame.progress);
        drawn.push_back(DrawnFrame{.transmission = frame.transmission, .center = center});

        const Transmission& transmission = transmissions(run.simulation)[frame.transmission];
        const bool flooded = frame_kind(run.simulation, transmission) == FrameKind::Flooded;
        const ImVec2 top_left = to_screen(canvas, center - half_size);
        const ImVec2 bottom_right = to_screen(canvas, center + half_size);
        draw_list.AddRectFilled(top_left, bottom_right,
                                to_u32(flooded ? FloodedFrameColor : FrameColor),
                                FrameRounding * zoom);
        draw_list.AddRect(top_left, bottom_right, to_u32(FrameBorderColor), FrameRounding * zoom);

        const std::string label = std::to_string(frame_number(transmission));
        const ImVec2 label_position{bottom_right.x + (2.0f * zoom), top_left.y};
        draw_list.AddText(font, FrameFontSize * zoom, label_position, to_u32(TextColor),
                          label.c_str());
    }
    return drawn;
}

// The world point under the mouse, when the mouse is over the canvas.
std::optional<Vec2> mouse_world(const Canvas& canvas) {
    if (!ImGui::IsItemHovered()) {
        return std::nullopt;
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const Vec2 mouse_view = Vec2{mouse.x, mouse.y} - canvas.origin;
    return engine::render::screen_to_world(canvas.camera, mouse_view);
}

// One line on the frame under the mouse: who sent it and, for a switch, why.
void frame_tooltip(const Canvas& canvas, const design::Document& doc, const RunSession& run,
                   std::span<const DrawnFrame> drawn) {
    const std::optional<Vec2> mouse = mouse_world(canvas);
    if (!mouse.has_value() || drawn.empty()) {
        return;
    }
    std::vector<Vec2> centers;
    centers.reserve(drawn.size());
    for (const DrawnFrame& frame : drawn) {
        centers.push_back(frame.center);
    }
    const std::optional<std::size_t> hit = frame_at(centers, *mouse);
    if (!hit.has_value()) {
        return;
    }
    const Transmission& transmission = transmissions(run.simulation)[drawn[*hit].transmission];
    std::string reason = frame_reason(run.simulation, transmission);
    if (reason.empty()) {
        reason = "sent by " + device_name(doc, transmission.sender);
    }
    const std::string text = "Frame " + std::to_string(frame_number(transmission)) + ": " + reason;
    ImGui::SetTooltip("%s", text.c_str());
}

// What the mouse is over, for the hover highlight. Nothing while dragging or
// when the Host, Switch or Router tool is on (a click there adds a device, it
// does not
// pick).
Item hovered_item(const design::Document& doc, const CanvasState& state, const Canvas& canvas,
                  bool editing) {
    const bool adding =
        (state.tool == Tool::Host) || (state.tool == Tool::Switch) || (state.tool == Tool::Router);
    const std::optional<Vec2> mouse = mouse_world(canvas);
    if (!mouse.has_value() || (state.drag != Drag::None) || (editing && adding)) {
        return Item{};
    }
    return hit_test(doc, *mouse, LinkPickPixels / canvas.camera.zoom);
}

void draw_canvas(const design::Document& doc, const CanvasState& state, const Canvas& canvas,
                 const RunSession* run, std::span<const DropMark> drops) {
    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    const ImVec2 min = to_imvec(canvas.origin);
    const ImVec2 max = to_imvec(canvas.origin + canvas.size);
    // Everything below is cut at the canvas's edges, even a device half
    // outside it.
    draw_list.PushClipRect(min, max, true);
    draw_list.AddRectFilled(min, max, to_u32(BackgroundColor));

    const Item hovered = hovered_item(doc, state, canvas, run == nullptr);
    // Back to front: grid, links, devices, port names, the cable being made,
    // the queues, then the frames on the cables, so a frame is never hidden.
    draw_grid(draw_list, canvas);
    draw_links(draw_list, canvas, doc, state, hovered);
    draw_devices(draw_list, canvas, doc, state, hovered);
    draw_port_labels(draw_list, canvas, doc);
    draw_pending_cable(draw_list, canvas, doc, state);
    std::vector<DrawnFrame> drawn;
    if (run != nullptr) {
        draw_queues(draw_list, canvas, doc, *run, drops);
        drawn = draw_frames(draw_list, canvas, doc, *run);
    }

    draw_list.PopClipRect();
    if (run != nullptr) {
        frame_tooltip(canvas, doc, *run, drawn);
    }
}

} // namespace

int diagram_window_flags() {
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTNEXTLINE(bugprone-signed-bitwise)
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void draw_diagram(design::Document& doc, CanvasState& state, const RunSession* run,
                  std::span<const DropMark> drops, bool keyboard_free, StatusMessage& status) {
    const bool editing = (run == nullptr);
    draw_toolbar(state, editing);

    // The canvas fills the rest of the panel. An invisible button covering it
    // receives the clicks: while a button is held it stays "active", even if
    // the mouse leaves the panel, which is what a drag needs.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const Vec2 size{std::max(available.x, 1.0f), std::max(available.y, 1.0f)};
    if (state.center_on_design) {
        state.camera = camera_centered(doc, size);
        state.center_on_design = false;
    }
    const Canvas canvas_before{
        .origin = {origin.x, origin.y},
        .size = size,
        .camera = state.camera,
    };
    // NOLINTBEGIN(bugprone-signed-bitwise): ImGui's flags are int enums (see above).
    const ImGuiButtonFlags buttons =
        ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle;
    // NOLINTEND(bugprone-signed-bitwise)
    ImGui::InvisibleButton("canvas", to_imvec(canvas_before.size), buttons);

    handle_input(doc, state, canvas_before, editing, keyboard_free, status);

    // Draw with the camera as the input left it (zoom and pan apply at once).
    Canvas canvas = canvas_before;
    canvas.camera = state.camera;
    draw_canvas(doc, state, canvas, run, drops);
    // Last: the menu is a new window, and the canvas's drawing above asks
    // ImGui about the invisible button, which must still be the last item.
    if (editing) {
        draw_port_menu(doc, state, status);
    }
}

} // namespace netsim::designer
