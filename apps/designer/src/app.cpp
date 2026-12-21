#include "app.hpp"

#include <engine/core/clock.hpp>
#include <engine/debug_ui/debug_ui.hpp>
#include <engine/math/vec4.hpp>
#include <engine/platform/input.hpp>
#include <engine/render/context.hpp>
#include <netsim/simulation.hpp>

#include <imgui.h>

// The DockBuilder functions are not in ImGui's stable API yet, so they live in
// its internal header.
#include <imgui_internal.h>

#include <string>

#include "canvas_panel.hpp"
#include "edit_menu.hpp"
#include "file_menu.hpp"
#include "frames_panel.hpp"
#include "help_menu.hpp"
#include "live_tables.hpp"
#include "properties.hpp"
#include "properties_panel.hpp"
#include "queues.hpp"
#include "run_panel.hpp"
#include "run_session.hpp"

namespace netsim::designer {

namespace {

// Panel titles. ImGui identifies a window by its title, so the docking layout
// refers to panels by these same strings.
constexpr const char* DiagramPanel = "Diagram";
constexpr const char* PropertiesPanel = "Properties";
constexpr const char* ProblemsPanel = "Problems";
constexpr const char* FramesPanel = "Frames";
constexpr const char* PingPanel = "Ping";

// Behind the panels; only visible if every panel is undocked and moved away.
constexpr engine::math::Vec4 BackgroundColor{0.10f, 0.10f, 0.12f, 1.0f};

// Errors in the status bar.
constexpr ImVec4 ErrorTextColor{1.0f, 0.45f, 0.40f, 1.0f};

// Share of the dock space each panel takes when the layout is built.
constexpr float RightColumnWidthRatio = 0.34f; // wide enough for a MAC table (#72)
constexpr float FramesHeightRatio = 0.48f;     // of the left column
constexpr float PingHeightRatio = 0.30f;       // of the right column
constexpr float ProblemsHeightRatio = 0.22f;   // of what Ping leaves

// Splits the dock space into five areas and puts one panel in each:
//
//     +-------------------------------+------------+
//     |                               | Properties |
//     |            Diagram            |            |
//     |                               |            |
//     +-------------------------------+            |
//     |                               +------------+
//     | Frames (list, fields, bytes)  |  Problems  |
//     |                               +------------+
//     |                               |    Ping    |
//     +-------------------------------+------------+
//
// The right column takes the whole height: during a run, Properties lists a
// switch's MAC table and its decisions, or a host's ARP cache (#72). The
// Frames panel keeps about the width it had (the field tree and the byte
// view side by side).
//
// It only says where panels go; ImGui places them when they are created later
// in the same frame.
void build_default_layout(ImGuiID dockspace_id, const ImGuiViewport& viewport) {
    // Start from an empty node, so this also works as "reset layout".
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, viewport.WorkSize);

    // Each split cuts a node in two: the returned id is the new part on the
    // given side, and the last argument receives what remains.
    ImGuiID center = dockspace_id;
    ImGuiID properties = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, RightColumnWidthRatio,
                                                     nullptr, &center);
    const ImGuiID bottom =
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, FramesHeightRatio, nullptr, &center);
    const ImGuiID ping = ImGui::DockBuilderSplitNode(properties, ImGuiDir_Down, PingHeightRatio,
                                                     nullptr, &properties);
    const ImGuiID problems = ImGui::DockBuilderSplitNode(properties, ImGuiDir_Down,
                                                         ProblemsHeightRatio, nullptr, &properties);

    ImGui::DockBuilderDockWindow(DiagramPanel, center);
    ImGui::DockBuilderDockWindow(PropertiesPanel, properties);
    ImGui::DockBuilderDockWindow(ProblemsPanel, problems);
    ImGui::DockBuilderDockWindow(FramesPanel, bottom);
    ImGui::DockBuilderDockWindow(PingPanel, ping);
    ImGui::DockBuilderFinish(dockspace_id);
}

void draw_menu_bar(App& app) {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    if (ImGui::BeginMenu("File")) {
        draw_file_menu_items(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        draw_edit_menu_items(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Reset layout")) {
            app.layout_built = false;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        draw_help_menu_items(app);
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

// A one-line bar along the bottom edge of the window. A "side bar" reserves
// that strip, so the dock space below does not cover it.
void draw_status_bar(ImGuiViewport& viewport, const StatusMessage& status) {
    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
    // NOLINTEND(bugprone-signed-bitwise)
    // A menu bar inside the side bar gives the text the same height and
    // padding as the main menu bar. BeginMenuBar is only called if the side
    // bar is visible (&& stops at the first false).
    if (ImGui::BeginViewportSideBar("##StatusBar", &viewport, ImGuiDir_Down,
                                    ImGui::GetFrameHeight(), flags) &&
        ImGui::BeginMenuBar()) {
        if (status.is_error) {
            ImGui::TextColored(ErrorTextColor, "%s", status.text.c_str());
        } else {
            ImGui::TextUnformatted(status.text.c_str());
        }
        ImGui::EndMenuBar();
    }
    // Unlike most ImGui pairs, End() is called whatever Begin returned.
    ImGui::End();
}

// Turns the real time since the last drawn frame into simulated time.
void update_simulation(App& app) {
    // Lap every frame, running or not, so a run never starts with the time
    // spent editing before it.
    const engine::core::Nanoseconds elapsed = engine::core::stopwatch_lap(app.frame_clock);
    if (!app.run) {
        // A new run starts with empty tables and no marks.
        app.live_tables = LiveTables{};
        app.drop_marks.clear();
        return;
    }
    const RealNanoseconds real = (elapsed > 0) ? static_cast<RealNanoseconds>(elapsed) : 0;
    const bool was_running = !app.run->paused;
    // The design cannot change during a run, so the problems of the document
    // are those of the running network: a SwitchLoop among them explains a
    // storm.
    switch (update_run(*app.run, real)) {
        case UpdateOutcome::Paused:
        case UpdateOutcome::Advanced:
            break;
        case UpdateOutcome::BudgetExceeded:
            app.status = StatusMessage{
                .text = budget_pause_message(app.problems.problems),
                .is_error = true,
            };
            break;
        case UpdateOutcome::RecordLimit:
            app.status = StatusMessage{
                .text = record_pause_message(transmissions(app.run->simulation).size(),
                                             app.problems.problems),
                .is_error = true,
            };
            break;
    }
    update_live_tables(app.live_tables, app.run->simulation, real);
    // The marks fade only while the run moves: a paused run keeps its picture.
    update_drop_marks(app.drop_marks, queue_views(app.run->simulation), was_running ? real : 0);
}

void draw_interface(App& app) {
    ImGuiViewport& viewport = *ImGui::GetMainViewport();

    // The bars come first: they shrink the viewport's work area, and the dock
    // space fills what is left.
    draw_menu_bar(app);
    draw_status_bar(viewport, app.status);

    const ImGuiID dockspace_id = ImGui::GetID("MainDockSpace");
    if (!app.layout_built) {
        build_default_layout(dockspace_id, viewport);
        app.layout_built = true;
    }
    ImGui::DockSpaceOverViewport(dockspace_id, &viewport);

    // The Diagram panel: run controls on top, then the tools and the canvas.
    // ImGui::Begin returns false when the panel is hidden; End() is still
    // required.
    if (ImGui::Begin(DiagramPanel, nullptr, diagram_window_flags())) {
        draw_run_controls(app.document, app.run, app.run_panel, app.canvas, app.status);
        draw_diagram(app.document, app.canvas, app.run ? &*app.run : nullptr, app.drop_marks,
                     !engine::debug_ui::wants_keyboard(*app.ui), app.status);
    }
    ImGui::End();

    // After the Diagram panel, which may have changed the document this frame.
    refresh_problems(app.problems, app.document.network);
    const RunView view{
        .run = app.run ? &*app.run : nullptr,
        .tables = &app.live_tables,
        .frames = &app.frames,
    };
    draw_properties_panel(PropertiesPanel, app.document, app.canvas.selection, app.properties,
                          app.problems, view, app.status);
    draw_problems_panel(ProblemsPanel, app.document, app.problems, app.canvas);
    draw_frames_panel(FramesPanel, app.document, app.run, app.frames, app.canvas,
                      engine::debug_ui::monospace_font(*app.ui));
    draw_ping_panel(PingPanel, app.document, app.run, app.run_panel, app.status);

    // The question and error windows go on top of the panels.
    update_file_commands(app);
    // Last: every panel has made this frame's change, and an opened design
    // has reset the history.
    update_edit_history(app);
}

} // namespace

void run_frame(App& app) {
    // ImGui receives the same events through the debug UI's event hook. The
    // window's close button (input.quit_requested) is handled by the File menu,
    // which asks about unsaved changes first.
    engine::platform::poll_events(*app.platform, app.input);

    engine::render::begin_frame(*app.context, *app.window);
    engine::render::clear(*app.context, BackgroundColor);

    update_simulation(app);

    engine::debug_ui::begin_debug_ui_frame(*app.ui);
    draw_interface(app);
    engine::debug_ui::end_debug_ui_frame(*app.ui);

    engine::render::present(*app.context, *app.window);
    // The frame has seen this frame's key presses and clicks.
    engine::platform::clear_input_transitions(app.input);
}

} // namespace netsim::designer
