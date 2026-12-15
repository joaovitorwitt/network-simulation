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
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "canvas_view.hpp"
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
constexpr float LinkThickness = 2.0f;
// A frame on a cable: a small rectangle with its number next to it.
constexpr float FrameWidth = 22.0f;
constexpr float FrameHeight = 14.0f;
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
constexpr ImVec4 TextColor{0.95f, 0.95f, 0.95f, 1.0f};
constexpr ImVec4 AddressColor{0.70f, 0.76f, 0.84f, 1.0f};
constexpr ImVec4 HoverColor{0.85f, 0.88f, 0.95f, 1.0f};
constexpr ImVec4 SelectionColor{1.00f, 0.75f, 0.25f, 1.0f};
constexpr ImVec4 CableColor{0.40f, 0.85f, 0.50f, 1.0f};
constexpr ImVec4 FrameColor{0.35f, 0.80f, 0.95f, 1.0f};
constexpr ImVec4 FrameBorderColor{0.05f, 0.20f, 0.30f, 1.0f};
constexpr ImVec4 RunNoticeColor{0.95f, 0.80f, 0.35f, 1.0f};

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
    if (ImGui::RadioButton("Cable", state.tool == Tool::Cable)) {
        state.tool = Tool::Cable;
    }
    ImGui::EndDisabled();
    if (state.tool != before) {
        // A half-made cable does not survive a change of tool.
        state.cable_start.reset();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("|  Zoom %ld%%", std::lround(state.camera.zoom * 100.0f));
    if (!editing) {
        ImGui::SameLine();
        ImGui::TextColored(RunNoticeColor, "|  Run mode: editing is off. Stop the run to edit.");
    }
}

// --- Input -------------------------------------------------------------------

void handle_cable_click(design::Document& doc, CanvasState& state, const Item& hit,
                        StatusMessage& status) {
    if (hit.kind != ItemKind::Device) {
        // A click on empty space or on a link cancels the cable.
        if (state.cable_start) {
            state.cable_start.reset();
            set_status(status, "Cable cancelled");
        }
        return;
    }
    if (!state.cable_start) {
        state.cable_start = hit.device;
        set_status(status, "Cable from " + device_name(doc, hit.device) +
                               ": click the device to connect it to (Escape cancels)");
        return;
    }
    const DeviceId from = *state.cable_start;
    state.cable_start.reset();
    const Result<LinkId> link = design::connect(doc, from, hit.device);
    if (!link) {
        // For example: "cannot connect "PC-1": all its interfaces are in use".
        set_error(status, link.error().message);
        return;
    }
    state.selection = link_item(link.value());
    set_status(status,
               "Connected " + device_name(doc, from) + " to " + device_name(doc, hit.device));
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
            if (state.cable_start == selection.device) {
                state.cable_start.reset();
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
// half-made cable, then the Host or Cable tool, then the selection.
void handle_escape(CanvasState& state, StatusMessage& status) {
    if (state.cable_start) {
        state.cable_start.reset();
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

void draw_links(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                const CanvasState& state, const Item& hovered) {
    const float zoom = canvas.camera.zoom;
    for (const LinkConfig& link : doc.network.links) {
        const auto a = doc.positions.find(link.a.device);
        const auto b = doc.positions.find(link.b.device);
        if ((a == doc.positions.end()) || (b == doc.positions.end())) {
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
        draw_list.AddLine(to_screen(canvas, to_vec2(a->second)),
                          to_screen(canvas, to_vec2(b->second)), to_u32(color),
                          std::max(thickness, 1.0f));
    }
}

void draw_devices(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                  const CanvasState& state, const Item& hovered) {
    const float zoom = canvas.camera.zoom;
    const Vec2 half_size{HostWidth / 2.0f, HostHeight / 2.0f};
    ImFont* font = ImGui::GetFont();
    const float font_size = NameFontSize * zoom;
    // In the same order as hit_test expects: the last device ends up on top.
    for (const DeviceConfig& device : doc.network.devices) {
        const auto position = doc.positions.find(device.id);
        if (position == doc.positions.end()) {
            continue;
        }
        const Vec2 center = to_vec2(position->second);
        const ImVec2 top_left = to_screen(canvas, center - half_size);
        const ImVec2 bottom_right = to_screen(canvas, center + half_size);
        draw_list.AddRectFilled(top_left, bottom_right, to_u32(HostFillColor), HostRounding * zoom);

        const Item item = device_item(device.id);
        ImVec4 border = HostBorderColor;
        float thickness = 1.0f;
        if (state.cable_start == device.id) {
            border = CableColor;
            thickness = 3.0f;
        } else if (state.selection == item) {
            border = SelectionColor;
            thickness = 3.0f;
        } else if (hovered == item) {
            border = HoverColor;
            thickness = 2.0f;
        }
        draw_list.AddRect(top_left, bottom_right, to_u32(border), HostRounding * zoom, 0,
                          thickness);

        // The name, centered. Text is drawn at the zoomed size, so ImGui
        // renders the glyphs at that size and they stay sharp (dynamic fonts,
        // ImGui 1.92+), instead of stretching a small texture.
        const ImVec2 text_size = font->CalcTextSizeA(font_size, std::numeric_limits<float>::max(),
                                                     0.0f, device.name.c_str());
        const ImVec2 screen_center = to_screen(canvas, center);
        const ImVec2 text_position{screen_center.x - (text_size.x / 2.0f),
                                   screen_center.y - (text_size.y / 2.0f)};
        draw_list.AddText(font, font_size, text_position, to_u32(TextColor), device.name.c_str());

        // Its address, centered under the box.
        const std::optional<Ipv4Prefix> ipv4 =
            device.interfaces.empty() ? std::nullopt : device.interfaces.front().ipv4;
        if (ipv4.has_value()) {
            const std::string address = to_string(*ipv4);
            const float address_size = AddressFontSize * zoom;
            const ImVec2 address_extent = font->CalcTextSizeA(
                address_size, std::numeric_limits<float>::max(), 0.0f, address.c_str());
            const ImVec2 address_position{screen_center.x - (address_extent.x / 2.0f),
                                          bottom_right.y + (AddressGap * zoom)};
            draw_list.AddText(font, address_size, address_position, to_u32(AddressColor),
                              address.c_str());
        }
    }
}

// The cable being made: from the first device to the mouse.
void draw_pending_cable(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                        const CanvasState& state) {
    if (!state.cable_start || !ImGui::IsItemHovered()) {
        return;
    }
    const auto start = doc.positions.find(*state.cable_start);
    if (start == doc.positions.end()) {
        return;
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    draw_list.AddLine(to_screen(canvas, to_vec2(start->second)), mouse, to_u32(CableColor),
                      std::max(LinkThickness * canvas.camera.zoom, 1.0f));
}

// Every frame on a cable at the run's current time, over the cables and the
// hosts, each with its number (as in the Frames panel) next to it.
void draw_frames(ImDrawList& draw_list, const Canvas& canvas, const design::Document& doc,
                 const RunSession& run) {
    const float zoom = canvas.camera.zoom;
    const Vec2 half_size{FrameWidth / 2.0f, FrameHeight / 2.0f};
    ImFont* font = ImGui::GetFont();
    for (const FrameInFlight& frame : frames_in_flight(run)) {
        // The run's copy of the network has the same links as the document:
        // the design cannot change during a run.
        const LinkConfig* link = design::find_link(doc, frame.link);
        if (link == nullptr) {
            continue;
        }
        const bool a_to_b = (frame.direction == Direction::AToB);
        const auto from = doc.positions.find(a_to_b ? link->a.device : link->b.device);
        const auto to = doc.positions.find(a_to_b ? link->b.device : link->a.device);
        if ((from == doc.positions.end()) || (to == doc.positions.end())) {
            continue;
        }
        const Vec2 center =
            frame_position(to_vec2(from->second), to_vec2(to->second), frame.progress);
        const ImVec2 top_left = to_screen(canvas, center - half_size);
        const ImVec2 bottom_right = to_screen(canvas, center + half_size);
        draw_list.AddRectFilled(top_left, bottom_right, to_u32(FrameColor), FrameRounding * zoom);
        draw_list.AddRect(top_left, bottom_right, to_u32(FrameBorderColor), FrameRounding * zoom);

        const Transmission& transmission = transmissions(run.simulation)[frame.transmission];
        const std::string label = std::to_string(frame_number(transmission));
        const ImVec2 label_position{bottom_right.x + (2.0f * zoom), top_left.y};
        draw_list.AddText(font, FrameFontSize * zoom, label_position, to_u32(TextColor),
                          label.c_str());
    }
}

// What the mouse is over, for the hover highlight. Nothing while dragging or
// when the Host tool is on (a click there adds a host, it does not pick).
Item hovered_item(const design::Document& doc, const CanvasState& state, const Canvas& canvas,
                  bool editing) {
    if (!ImGui::IsItemHovered() || (state.drag != Drag::None) ||
        (editing && (state.tool == Tool::Host))) {
        return Item{};
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const Vec2 mouse_view = Vec2{mouse.x, mouse.y} - canvas.origin;
    return hit_test(doc, engine::render::screen_to_world(canvas.camera, mouse_view),
                    LinkPickPixels / canvas.camera.zoom);
}

void draw_canvas(const design::Document& doc, const CanvasState& state, const Canvas& canvas,
                 const RunSession* run) {
    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    const ImVec2 min = to_imvec(canvas.origin);
    const ImVec2 max = to_imvec(canvas.origin + canvas.size);
    // Everything below is cut at the canvas's edges, even a device half
    // outside it.
    draw_list.PushClipRect(min, max, true);
    draw_list.AddRectFilled(min, max, to_u32(BackgroundColor));

    const Item hovered = hovered_item(doc, state, canvas, run == nullptr);
    // Back to front: grid, links, devices, the cable being made, then the
    // frames on the cables, so a frame is never hidden.
    draw_grid(draw_list, canvas);
    draw_links(draw_list, canvas, doc, state, hovered);
    draw_devices(draw_list, canvas, doc, state, hovered);
    draw_pending_cable(draw_list, canvas, doc, state);
    if (run != nullptr) {
        draw_frames(draw_list, canvas, doc, *run);
    }

    draw_list.PopClipRect();
}

} // namespace

int diagram_window_flags() {
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTNEXTLINE(bugprone-signed-bitwise)
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void draw_diagram(design::Document& doc, CanvasState& state, const RunSession* run,
                  bool keyboard_free, StatusMessage& status) {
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
    draw_canvas(doc, state, canvas, run);
}

} // namespace netsim::designer
