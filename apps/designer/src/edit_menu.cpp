#include "edit_menu.hpp"

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <imgui.h>

#include <cstdint>
#include <optional>

#include "app.hpp"
#include "cable_tool.hpp"
#include "canvas_panel.hpp"
#include "edit_history.hpp"
#include "properties.hpp"

namespace netsim::designer {

namespace {

enum class Direction : std::uint8_t { Undo, Redo };

// The device being dragged, whose position is not a step until the drag ends.
std::optional<DeviceId> dragged_device(const App& app) {
    if (app.canvas.drag == Drag::MoveDevice) {
        return app.canvas.dragged_device;
    }
    return std::nullopt;
}

// Undo and redo are possible: Edit mode, no drag, no file dialog waiting.
bool history_free(const App& app) {
    return !app.run.has_value() && (app.canvas.drag != Drag::MoveDevice) &&
           !app.file_menu.dialog_open;
}

void step(App& app, Direction direction) {
    if (!history_free(app)) {
        return;
    }
    // A change made this frame, before the menu or the key, is a step first.
    record_edits(app.history, app.document, std::nullopt);
    const bool done = (direction == Direction::Undo) ? undo_edit(app.history, app.document)
                                                     : redo_edit(app.history, app.document);
    if (!done) {
        return;
    }
    // What the panels remembered about the document that is gone: a selection
    // that no longer exists, a cable started on a removed device, and text
    // typed into a field, which belonged to the document before the step.
    CanvasState& canvas = app.canvas;
    canvas.selection = existing_item(app.document, canvas.selection);
    if (const std::optional<DeviceId> start = draft_device(canvas.cable);
        start && (design::find_device(app.document, *start) == nullptr)) {
        cancel_cable(canvas.cable);
        canvas.open_port_menu = false;
    }
    app.properties = PropertiesState{};
    app.status = StatusMessage{
        .text = (direction == Direction::Undo) ? "Undone" : "Redone",
        .is_error = false,
    };
}

} // namespace

void draw_edit_menu_items(App& app) {
    const bool free = history_free(app);
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, free && can_undo_edit(app.history))) {
        step(app, Direction::Undo);
    }
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, free && can_redo_edit(app.history))) {
        step(app, Direction::Redo);
    }
}

void update_edit_history(App& app) {
    if (!app.run.has_value()) {
        record_edits(app.history, app.document, dragged_device(app));
    }
    // A text field with the keyboard keeps Ctrl+Z for itself.
    if (ImGui::GetIO().WantTextInput) {
        return;
    }
    // RouteGlobal: whichever panel has focus, but not under a modal window.
    // ImGui's key chords are plain ints combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_RouteGlobal)) {
        step(app, Direction::Undo);
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiInputFlags_RouteGlobal) ||
        ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, ImGuiInputFlags_RouteGlobal)) {
        step(app, Direction::Redo);
    }
    // NOLINTEND(bugprone-signed-bitwise)
}

} // namespace netsim::designer
