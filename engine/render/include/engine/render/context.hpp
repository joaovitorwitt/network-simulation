#pragma once

// The OpenGL context: the connection between the program and the GPU driver,
// tied to one window. See carcosa ADR-0011.
//
//     Result<Window> window = create_window(platform, {.opengl = true});
//     Result<Context> context = create_context(window.value(), {});
//     while (running) {
//         begin_frame(context.value(), window.value());
//         clear(context.value(), {0.1f, 0.1f, 0.12f, 1.0f});
//         // ... draw ...
//         present(context.value(), window.value());
//     }
//
// Destruction order: the Context must be destroyed before its Window, so
// declare it after the Window.

#include <memory>

#include "engine/core/result.hpp"
#include "engine/math/vec4.hpp"
#include "engine/platform/window.hpp"

// SDL's context type, declared but not defined (as SDL_Window in window.hpp).
struct SDL_GLContextState;

namespace engine::render {

namespace detail {

// Destroys the OpenGL context. Defined in context.cpp.
struct ContextDeleter {
    void operator()(SDL_GLContextState* context) const;
};

} // namespace detail

struct ContextDesc {
    // Vertical sync: wait for the display's next refresh before showing a
    // frame. Prevents "tearing" and limits the loop to the refresh rate (for
    // example 60 frames per second), so it does not use a CPU core at 100%.
    bool vsync = true;
};

// Owns an OpenGL context. Move-only.
struct Context {
    std::unique_ptr<SDL_GLContextState, detail::ContextDeleter> handle;
};

// Creates an OpenGL 3.3 core context on a window created with
// WindowDesc{.opengl = true}, makes it current and loads the OpenGL functions.
// In debug builds, OpenGL errors are logged automatically from then on.
[[nodiscard]] core::Result<Context> create_context(platform::Window& window,
                                                   const ContextDesc& desc);

// Prepares a frame: makes the drawing area match the window's current size in
// pixels (it changes when the window is resized).
void begin_frame(Context& context, const platform::Window& window);

// Fills the whole drawing area with one color ({red, green, blue, alpha}, each
// from 0 to 1).
void clear(Context& context, math::Vec4 color);

// Shows the finished frame (swaps the hidden and visible buffers). With vsync
// on, this waits for the display's next refresh.
void present(Context& context, platform::Window& window);

} // namespace engine::render
