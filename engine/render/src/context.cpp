#include "engine/render/context.hpp"

#include <SDL3/SDL.h>
#include <glad/gl.h>

#include <memory>
#include <string>

#include "engine/core/assert.hpp"
#include "engine/core/log.hpp"
#include "engine/core/result.hpp"
#include "engine/math/vec4.hpp"
#include "engine/platform/sdl_access.hpp"
#include "engine/platform/window.hpp"

namespace engine::render {

namespace {

#ifndef NDEBUG
// Called by the driver for every message of a debug context (GL_KHR_debug):
// errors, warnings about slow or deprecated usage, and information.
void GLAD_API_PTR on_gl_debug_message(GLenum /*source*/, GLenum type, GLuint id, GLenum severity,
                                      GLsizei /*length*/, const GLchar* message,
                                      const void* /*user_param*/) {
    // "Notification" messages are informational and very frequent on some
    // drivers ("buffer will use video memory"); skip them.
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) {
        return;
    }
    if (type == GL_DEBUG_TYPE_ERROR) {
        core::log_error("OpenGL error {}: {}", id, message);
    } else if (type == GL_DEBUG_TYPE_PERFORMANCE) {
        // Hints such as "shader recompiled based on GL state", common on NVIDIA
        // at startup. Useful when optimizing, noise otherwise.
        core::log_debug("OpenGL performance note {}: {}", id, message);
    } else {
        core::log_warning("OpenGL message {}: {}", id, message);
    }
}
#endif

// glGetString returns unsigned characters; convert for printing.
const char* gl_string(GLenum name) {
    const GLubyte* text = glGetString(name);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return text != nullptr ? reinterpret_cast<const char*>(text) : "(unknown)";
}

} // namespace

void detail::ContextDeleter::operator()(SDL_GLContextState* context) const {
    SDL_GL_DestroyContext(context);
}

core::Result<Context> create_context(platform::Window& window, const ContextDesc& desc) {
    SDL_Window* sdl_window = platform::sdl_window(window);
    NETSIM_ASSERT(sdl_window != nullptr, "create_context needs a live window");

    // Also makes the new context current: OpenGL calls on this thread go to it.
    SDL_GLContext gl_context = SDL_GL_CreateContext(sdl_window);
    if (gl_context == nullptr) {
        return core::Error{
            std::string{"could not create the OpenGL context: "} + SDL_GetError() +
                " (was the window created with WindowDesc{.opengl = true}?)",
        };
    }
    Context context{
        .handle = std::unique_ptr<SDL_GLContextState, detail::ContextDeleter>{gl_context},
    };

    // Ask the driver for the address of every OpenGL function (see
    // third_party/glad/README.md). Returns 0 on failure, otherwise the version.
    const int version = gladLoadGL(SDL_GL_GetProcAddress);
    if (version == 0) {
        return core::Error{"could not load the OpenGL functions"};
    }
    const int major = GLAD_VERSION_MAJOR(version);
    const int minor = GLAD_VERSION_MINOR(version);
    if (major < 3 || (major == 3 && minor < 3)) {
        return core::Error{
            std::string{"OpenGL 3.3 is required, but the driver provides "} +
                std::to_string(major) + "." + std::to_string(minor),
        };
    }
    core::log_info("OpenGL {}.{}: {} ({})", major, minor, gl_string(GL_RENDERER),
                   gl_string(GL_VENDOR));

#ifndef NDEBUG
    // The extension is present when the driver supports it; the debug context
    // itself was requested by the platform when the window was created.
    if (GLAD_GL_KHR_debug != 0) {
        glEnable(GL_DEBUG_OUTPUT);
        // Report each message during the call that caused it, so a breakpoint
        // in on_gl_debug_message shows the guilty call in the call stack.
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(on_gl_debug_message, nullptr);
    }
#endif

    if (!SDL_GL_SetSwapInterval(desc.vsync ? 1 : 0)) {
        core::log_warning("could not set vertical sync: {}", SDL_GetError());
    }
    return context;
}

void begin_frame(Context& context, const platform::Window& window) {
    NETSIM_ASSERT(context.handle != nullptr, "begin_frame needs a live context");
    const platform::WindowSize pixels = platform::window_size_in_pixels(window);
    // The viewport is the rectangle of the window that drawing goes to.
    glViewport(0, 0, pixels.width, pixels.height);
}

void clear(Context& context, math::Vec4 color) {
    NETSIM_ASSERT(context.handle != nullptr, "clear needs a live context");
    glClearColor(color.x, color.y, color.z, color.w);
    glClear(GL_COLOR_BUFFER_BIT);
}

void present(Context& context, platform::Window& window) {
    NETSIM_ASSERT(context.handle != nullptr, "present needs a live context");
    SDL_GL_SwapWindow(platform::sdl_window(window));
}

} // namespace engine::render
