#pragma once

// The designer's state and its frame function.
//
// main() creates the platform, the window, the OpenGL context and the UI, then
// calls run_frame() until `running` becomes false. Everything one frame does is
// in run_frame(), so that a browser, which owns the loop and calls the program
// once per frame, can drive the same code later (ADR-0011, ADR-0013).

#include <engine/core/clock.hpp>
#include <engine/debug_ui/debug_ui.hpp>
#include <engine/platform/input.hpp>
#include <engine/platform/platform.hpp>
#include <engine/platform/window.hpp>
#include <engine/render/context.hpp>
#include <netsim/design/document.hpp>

#include <optional>
#include <vector>

#include "canvas_panel.hpp"
#include "document_file.hpp"
#include "edit_history.hpp"
#include "file_menu.hpp"
#include "frames_panel.hpp"
#include "live_tables.hpp"
#include "properties.hpp"
#include "queues.hpp"
#include "run_panel.hpp"
#include "run_session.hpp"

namespace netsim::designer {

struct App {
    // Not owned: main() owns these and destroys them after the App is done.
    engine::platform::Platform* platform = nullptr;
    engine::platform::Window* window = nullptr;
    engine::render::Context* context = nullptr;
    engine::debug_ui::DebugUi* ui = nullptr;

    engine::platform::Input input{};
    // Becomes false when the user closes the window or picks File > Exit, and
    // any unsaved changes were saved or discarded.
    bool running = true;
    // False until the panels have been put in their default places. Set back to
    // false by View > Reset layout.
    bool layout_built = false;

    // The design being edited, and the Diagram panel's view of it.
    design::Document document{};
    // The file it is saved in, and the File menu (New, Open, Save, Export).
    DocumentFile file{};
    // Undo and redo (Edit menu, #74). Starts with the empty document above.
    EditHistory history{};
    FileMenuState file_menu{};
    CanvasState canvas{};
    // The status bar's text: what the last action did, or why it failed.
    StatusMessage status{};
    // The text being typed in the Properties panel, and what validate() says
    // about the design (checked again only when it changes).
    PropertiesState properties{};
    ProblemList problems{};

    // The current run, empty in Edit mode (ADR-0009), and its controls.
    std::optional<RunSession> run = std::nullopt;
    RunPanelState run_panel{};
    // The Frames panel's list and the frame being inspected.
    FramesPanelState frames{};
    // What the Properties panel's live tables remember: recent changes, each
    // switch's decisions.
    LiveTables live_tables{};
    // The red marks of queues that dropped a frame a moment ago (#73).
    // The {} is for GCC: main() builds the App with designated initializers,
    // and -Wmissing-field-initializers wants every member to have one.
    std::vector<DropMark> drop_marks{}; // NOLINT(readability-redundant-member-init)
    // Measures the real time between drawn frames, which the run turns into
    // simulated time.
    engine::core::Stopwatch frame_clock = engine::core::stopwatch_start();
};

// Reads input, builds the interface and shows one frame.
void run_frame(App& app);

} // namespace netsim::designer
