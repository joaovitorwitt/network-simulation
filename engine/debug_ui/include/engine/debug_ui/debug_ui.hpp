#pragma once

// Debug UI: developer tools drawn with Dear ImGui. See carcosa ADR-0013.
//
//     Result<DebugUi> ui = init_debug_ui(platform, window, context, {});
//     // each frame, after drawing the scene and before present():
//     begin_debug_ui_frame(ui.value());
//     ImGui::Begin("Simulation");
//     ImGui::SliderFloat("Speed", &speed, 0.0f, 2.0f);
//     ImGui::End();
//     end_debug_ui_frame(ui.value());
//
// Between begin and end, call ImGui directly (#include <imgui.h>); its demo
// window, ImGui::ShowDemoWindow(), shows every widget with its code.
//
// When ImGui is using the mouse or keyboard (a click on a slider, typing in a
// text field), wants_mouse() / wants_keyboard() return true, and the application should
// ignore that input so the click does not also act on the world.
//
// Only one DebugUi may exist at a time (ImGui has one global context). It must
// be destroyed before the Context, Window and Platform it was created with:
// declare it after them.

#include <memory>
#include <string>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/platform/platform.hpp"
#include "engine/platform/window.hpp"
#include "engine/render/context.hpp"

// ImGui's font type; code that uses one includes <imgui.h>.
struct ImFont;

namespace engine::debug_ui {

namespace detail {

struct DebugUiState;

// Shuts ImGui and its backends down. Defined in debug_ui.cpp.
struct DebugUiStateDeleter {
    void operator()(DebugUiState* state) const;
};

} // namespace detail

struct DebugUiDesc {
    // A TrueType font for the UI. Empty: ImGui's small built-in pixel font.
    std::string font_path;
    f32 font_size = 16.0f;
    // A second, monospace font, for text whose characters must line up in
    // columns (a hexadecimal dump). Empty: none; monospace_font() returns null.
    std::string monospace_font_path;
    f32 monospace_font_size = 16.0f;
    // Let ImGui windows dock into each other and into a dock space
    // (ImGui::DockSpaceOverViewport), like the panels of an IDE (ADR-0011).
    // Separate operating system windows (multi-viewport) stay off.
    bool docking = false;
};

// Owns the debug UI. Move-only.
struct DebugUi {
    std::unique_ptr<detail::DebugUiState, detail::DebugUiStateDeleter> state;
};

[[nodiscard]] core::Result<DebugUi> init_debug_ui(platform::Platform& platform,
                                                  platform::Window& window,
                                                  render::Context& context,
                                                  const DebugUiDesc& desc);

// Starts a UI frame: ImGui calls are allowed until end_debug_ui_frame.
void begin_debug_ui_frame(DebugUi& ui);

// Draws the UI built since begin_debug_ui_frame on top of the frame.
void end_debug_ui_frame(DebugUi& ui);

[[nodiscard]] bool wants_mouse(const DebugUi& ui);
[[nodiscard]] bool wants_keyboard(const DebugUi& ui);

// The monospace font of DebugUiDesc, to pass to ImGui::PushFont(font, 0.0f).
// Null when none was asked for or it could not be loaded: then keep the UI's
// font, which is not monospace.
[[nodiscard]] ImFont* monospace_font(const DebugUi& ui);

} // namespace engine::debug_ui
