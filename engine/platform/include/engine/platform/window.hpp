#pragma once

// Windows. See carcosa ADR-0010.
//
//     Result<Window> window = create_window(platform.value(), {.title = "my tool"});
//     if (!window) { ... }
//     // When `window` goes out of scope, the window closes.
//
// A Window must be destroyed before the Platform that created it.

#include <memory>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/platform/platform.hpp"

// SDL's window type, declared but not defined: holding a pointer to it does not
// require SDL's headers, so code that uses Window never includes SDL.
struct SDL_Window;

namespace engine::platform {

namespace detail {

// Closes the window when its owner is destroyed. Defined in window.cpp.
struct WindowDeleter {
    void operator()(SDL_Window* window) const;
};

} // namespace detail

struct WindowDesc {
    const char* title = "netsim";
    i32 width = 1280; // in screen coordinates (pixels on most displays)
    i32 height = 720;
    bool resizable = true;
    // Prepare the window for OpenGL 3.3 core rendering (the render module).
    // Off by default because headless test windows cannot do OpenGL.
    bool opengl = false;
};

// Owns a window. Move-only, like Platform.
struct Window {
    std::unique_ptr<SDL_Window, detail::WindowDeleter> handle;
};

struct WindowSize {
    i32 width;
    i32 height;
};

// Creates a window. Fails with SDL's error message if the operating system
// refuses (for example, no display).
[[nodiscard]] core::Result<Window> create_window(const Platform& platform, const WindowDesc& desc);

// The current size of the window's area, in screen coordinates. Changes when
// the user resizes the window. Mouse positions use these coordinates.
[[nodiscard]] WindowSize window_size(const Window& window);

// The same area in physical pixels. On high-DPI displays (a "200%" scaling
// setting, Retina screens) this is larger than window_size(); rendering needs
// pixels.
[[nodiscard]] WindowSize window_size_in_pixels(const Window& window);

void set_window_title(Window& window, const char* title);

} // namespace engine::platform
