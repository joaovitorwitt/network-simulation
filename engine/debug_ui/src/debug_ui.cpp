#include "engine/debug_ui/debug_ui.hpp"

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <memory>
#include <string>

#include "engine/core/assert.hpp"
#include "engine/core/log.hpp"
#include "engine/core/result.hpp"
#include "engine/platform/platform.hpp"
#include "engine/platform/sdl_access.hpp"
#include "engine/platform/window.hpp"
#include "engine/render/context.hpp"

namespace engine::debug_ui {

namespace {

// ImGui keeps one global context, so only one DebugUi may exist; this flag
// mirrors that global state.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
bool debug_ui_exists = false;

// Receives every SDL event from poll_events (the platform's event hook) and
// gives it to ImGui's SDL backend, which turns it into mouse, keyboard and text
// input for ImGui.
void forward_event_to_imgui(const SDL_Event& event, void* /*user_data*/) {
    ImGui_ImplSDL3_ProcessEvent(&event);
}

} // namespace

namespace detail {

struct DebugUiState {
    platform::Platform* platform = nullptr; // not owned; to remove the event hook
    bool in_frame = false;
    ImFont* monospace_font = nullptr; // owned by ImGui's font atlas
};

void DebugUiStateDeleter::operator()(DebugUiState* state) const {
    platform::set_sdl_event_hook(*state->platform, nullptr, nullptr);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    debug_ui_exists = false;
    std::default_delete<DebugUiState>{}(state);
}

} // namespace detail

core::Result<DebugUi> init_debug_ui(platform::Platform& platform, platform::Window& window,
                                    render::Context& context, const DebugUiDesc& desc) {
    NETSIM_ASSERT(!debug_ui_exists, "only one DebugUi may exist at a time");

    // Checks that the ImGui headers we compiled against match the library.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // ImGui normally saves window positions to imgui.ini in the working
    // directory; that would scatter files wherever the program was started.
    io.IniFilename = nullptr;
    if (desc.docking) {
        // ImGui's flags are plain int enums, combined with |: that is its API.
        // NOLINTNEXTLINE(bugprone-signed-bitwise)
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    }
    ImGui::StyleColorsDark();

    if ((!desc.font_path.empty()) &&
        (io.Fonts->AddFontFromFileTTF(desc.font_path.c_str(), desc.font_size) == nullptr)) {
        core::log_warning("debug UI: could not load font '{}', using the built-in one",
                          desc.font_path);
    }
    ImFont* monospace = nullptr;
    if (!desc.monospace_font_path.empty()) {
        // The first font added is the UI's: keep ImGui's own if none was given.
        if (io.Fonts->Fonts.empty()) {
            io.Fonts->AddFontDefault();
        }
        monospace = io.Fonts->AddFontFromFileTTF(desc.monospace_font_path.c_str(),
                                                 desc.monospace_font_size);
        if (monospace == nullptr) {
            core::log_warning("debug UI: could not load font '{}'", desc.monospace_font_path);
        }
    }

    // The backends: SDL3 for input, OpenGL 3 for drawing. The context handle
    // is SDL's OpenGL context (an SDL_GLContext).
    if (!ImGui_ImplSDL3_InitForOpenGL(platform::sdl_window(window), context.handle.get())) {
        ImGui::DestroyContext();
        return core::Error{"debug UI: the ImGui SDL3 backend failed to initialize"};
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330 core")) {
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        return core::Error{"debug UI: the ImGui OpenGL 3 backend failed to initialize"};
    }

    platform::set_sdl_event_hook(platform, forward_event_to_imgui, nullptr);
    debug_ui_exists = true;

    auto state = std::make_unique<detail::DebugUiState>();
    state->platform = &platform;
    state->monospace_font = monospace;
    return DebugUi{
        .state =
            std::unique_ptr<detail::DebugUiState, detail::DebugUiStateDeleter>{state.release()},
    };
}

void begin_debug_ui_frame(DebugUi& ui) {
    NETSIM_ASSERT(!ui.state->in_frame, "begin_debug_ui_frame called twice without end");
    ui.state->in_frame = true;
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void end_debug_ui_frame(DebugUi& ui) {
    NETSIM_ASSERT(ui.state->in_frame, "end_debug_ui_frame called without begin");
    ui.state->in_frame = false;
    // Render() turns this frame's ImGui calls into triangles; the OpenGL
    // backend draws them (saving and restoring the OpenGL state it changes).
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool wants_mouse(const DebugUi& ui) {
    NETSIM_ASSERT(ui.state != nullptr, "wants_mouse needs a live DebugUi");
    return ImGui::GetIO().WantCaptureMouse;
}

bool wants_keyboard(const DebugUi& ui) {
    NETSIM_ASSERT(ui.state != nullptr, "wants_keyboard needs a live DebugUi");
    return ImGui::GetIO().WantCaptureKeyboard;
}

ImFont* monospace_font(const DebugUi& ui) {
    NETSIM_ASSERT(ui.state != nullptr, "monospace_font needs a live DebugUi");
    return ui.state->monospace_font;
}

} // namespace engine::debug_ui
