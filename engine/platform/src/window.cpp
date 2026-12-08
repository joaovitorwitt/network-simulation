#include "engine/platform/window.hpp"

#include <SDL3/SDL.h>

#include <memory>
#include <string>

#include "engine/core/assert.hpp"
#include "engine/core/result.hpp"
#include "engine/platform/platform.hpp"

namespace engine::platform {

namespace {

// Requests an OpenGL 3.3 core context (carcosa ADR-0003). SDL needs these settings
// before the window is created, because on some systems the window's pixel
// format depends on them.
void set_opengl_attributes() {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    // Core profile: only the modern API, without the functions removed in 3.1.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    // Double buffering: draw into a hidden buffer, then show it all at once.
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // Built as unsigned (bit flags), converted once for SDL, which takes an int.
    // Not const: the #if blocks below change it, but not in every configuration
    // (a Release build off macOS changes nothing, which misc-const-correctness flags).
    Uint32 context_flags = 0; // NOLINT(misc-const-correctness)
#ifdef __APPLE__
    // macOS only provides core profiles that are "forward compatible".
    context_flags |= SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG;
#endif
#ifndef NDEBUG
    // A debug context reports errors as messages (logged by the render module).
    context_flags |= SDL_GL_CONTEXT_DEBUG_FLAG;
#endif
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, static_cast<int>(context_flags));
}

} // namespace

void detail::WindowDeleter::operator()(SDL_Window* window) const {
    SDL_DestroyWindow(window);
}

core::Result<Window> create_window(const Platform& platform, const WindowDesc& desc) {
    NETSIM_ASSERT(platform.state != nullptr, "create_window needs an initialized Platform");
    NETSIM_ASSERT(desc.title != nullptr, "the window title cannot be null");
    NETSIM_ASSERT(desc.width > 0 && desc.height > 0, "the window size must be positive");

    SDL_WindowFlags flags = 0;
    if (desc.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (desc.opengl) {
        flags |= SDL_WINDOW_OPENGL;
        set_opengl_attributes();
    }
    SDL_Window* window = SDL_CreateWindow(desc.title, desc.width, desc.height, flags);
    if (window == nullptr) {
        return core::Error{std::string{"could not create the window: "} + SDL_GetError()};
    }
    return Window{.handle = std::unique_ptr<SDL_Window, detail::WindowDeleter>{window}};
}

WindowSize window_size(const Window& window) {
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window.handle.get(), &width, &height);
    return WindowSize{.width = width, .height = height};
}

WindowSize window_size_in_pixels(const Window& window) {
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window.handle.get(), &width, &height);
    return WindowSize{.width = width, .height = height};
}

// Non-const on purpose: the window changes, even though C++ only sees a pointer
// being passed to SDL.
void set_window_title(Window& window, const char* title) {
    NETSIM_ASSERT(title != nullptr, "the window title cannot be null");
    SDL_SetWindowTitle(window.handle.get(), title);
}

} // namespace engine::platform
