#pragma once

// The Diagram panel: draws the design and turns mouse and keyboard input into
// document operations (#15). The geometry it relies on is in canvas_view.hpp.
// During a run (#17) it only selects, pans and zooms, and shows the frames;
// hovering a frame says why it is there (#71).
//
// Mouse and keys:
//
//     wheel                          zoom, keeping the point under the mouse
//     middle drag, Space + left drag pan
//     left click (Select tool)       select a device or a link; drag a device
//                                    to move it
//     left click (Host tool)         add a host
//     left click (Switch tool)       add a switch
//     left click (Router tool)       add a router
//     left click (Cable tool)        first device, then second: connect them;
//                                    on a device with several free
//                                    interfaces (a switch, a router), a menu
//                                    asks which
//     Delete                         remove the selection
//     Escape                         cancel a cable, then go back to Select

#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "cable_tool.hpp"
#include "canvas_view.hpp"
#include "queues.hpp"
#include "run_session.hpp"

namespace netsim::designer {

enum class Tool : std::uint8_t {
    Select,
    Host,
    Switch,
    Router,
    Cable,
};

// What the left or middle button is doing while it is held down.
enum class Drag : std::uint8_t {
    None,
    MoveDevice, // dragging a device (Select tool)
    Pan,        // moving the view
};

// One line of feedback for the status bar.
struct StatusMessage {
    std::string text = "Ready";
    bool is_error = false;
};

// Everything the panel remembers between frames. The document itself is not
// here: the panel edits a Document it is given.
struct CanvasState {
    engine::render::Camera2D camera{};
    Tool tool = Tool::Select;
    Item selection{};

    Drag drag = Drag::None;
    DeviceId dragged_device{};
    // The device's position minus the mouse's world position when the drag
    // started, so the device does not jump to center itself on the mouse.
    engine::math::Vec2 drag_offset{0.0f, 0.0f};

    // With the Cable tool, the cable being made (cable_tool.hpp): empty before
    // the first click and after the second.
    CableDraft cable;
    // Set when click_device opened a port menu: the next draw opens the popup
    // (ImGui opens popups by name, from the window that draws them).
    bool open_port_menu = false;

    // Set when a design is opened: the next frame moves the camera to show
    // it (camera_centered), once the canvas's size is known.
    bool center_on_design = false;
};

// The flags the Diagram panel's window needs: the wheel zooms the canvas, it
// must not also scroll the panel.
[[nodiscard]] int diagram_window_flags();

// Draws the tools and the canvas inside the current ImGui window (the Diagram
// panel) and applies this frame's input to doc. keyboard_free is false while
// ImGui uses the keyboard (a text field has focus, a widget is held):
// shortcuts are then ignored.
//
// run is the current run, or nullptr in Edit mode. During a run the editing
// tools are off (selecting, panning and zooming still work) and the frames on
// the cables are drawn, with the queues that hold frames and the marks of
// recent drops (`drops`, from update_drop_marks).
void draw_diagram(design::Document& doc, CanvasState& state, const RunSession* run,
                  std::span<const DropMark> drops, bool keyboard_free, StatusMessage& status);

} // namespace netsim::designer
