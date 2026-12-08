#include "engine/platform/platform.hpp"

#include <SDL3/SDL.h>

#include <memory>
#include <string>

#include "engine/core/assert.hpp"
#include "engine/core/result.hpp"
#include "engine/platform/sdl_access.hpp"
#include "platform_state.hpp"

namespace engine::platform {

namespace {

// SDL has one global state, so only one Platform may exist at a time; this
// flag mirrors that global state.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
bool platform_exists = false;

} // namespace

namespace detail {

void PlatformStateDeleter::operator()(PlatformState* state) const {
    SDL_Quit();
    platform_exists = false;
    // std::default_delete is what std::unique_ptr uses normally: it frees the
    // object created with std::make_unique in init_platform.
    std::default_delete<PlatformState>{}(state);
}

} // namespace detail

core::Result<Platform> init_platform(const PlatformDesc& desc) {
    NETSIM_ASSERT(!platform_exists, "only one Platform may exist at a time");

    // Hints are SDL's settings. They must be set before SDL_Init.
    if (desc.headless) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    } else {
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    }

    // Our programs use a normal main() instead of SDL's main wrapper
    // (SDL_main.h). SDL3 does not need the wrapper on Windows, Linux and macOS;
    // platforms that do (iOS, Android, some consoles) will need it when added.

    // SDL_INIT_VIDEO also starts the event system.
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return core::Error{std::string{"could not initialize SDL: "} + SDL_GetError()};
    }
    platform_exists = true;

    auto state = std::make_unique<detail::PlatformState>();
    state->headless = desc.headless;
    // Move the state into a unique_ptr that uses our deleter, so destroying the
    // Platform also shuts SDL down.
    return Platform{
        .state =
            std::unique_ptr<detail::PlatformState, detail::PlatformStateDeleter>{state.release()},
    };
}

void set_sdl_event_hook(Platform& platform, SdlEventHook hook, void* user_data) {
    NETSIM_ASSERT(platform.state != nullptr, "set_sdl_event_hook needs an initialized Platform");
    platform.state->event_hook = hook;
    platform.state->event_hook_user_data = user_data;
}

} // namespace engine::platform
