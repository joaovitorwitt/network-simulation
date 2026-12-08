#pragma once

// ENGINE-ONLY escape hatch to SDL (carcosa ADR-0010). Applications must not include this file:
// application code uses only engine types, so SDL can be replaced without changing it.
//
// Engine modules that integrate with SDL directly (render, to create an OpenGL
// context; debug_ui, for Dear ImGui) use it to reach the SDL objects behind
// the engine's types. They link SDL3 themselves.

#include "engine/platform/platform.hpp"
#include "engine/platform/window.hpp"

struct SDL_Window;
// SDL_Event is a C union; declaring it here lets the hook type mention it
// without including SDL's headers. The name is SDL's, so our naming rules do
// not apply to it.
union SDL_Event; // NOLINT(readability-identifier-naming)

namespace engine::platform {

// The SDL window behind an engine Window. The Window still owns it.
[[nodiscard]] inline SDL_Window* sdl_window(const Window& window) {
    return window.handle.get();
}

// A function that receives every SDL event poll_events() takes from the queue,
// before it is translated into Input. user_data is passed back unchanged (the
// usual C way to give a callback its context).
using SdlEventHook = void (*)(const SDL_Event& event, void* user_data);

// Installs the hook (one at a time; nullptr removes it). The debug UI uses it
// to feed Dear ImGui (carcosa ADR-0013).
void set_sdl_event_hook(Platform& platform, SdlEventHook hook, void* user_data);

} // namespace engine::platform
