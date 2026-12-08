#pragma once

// PRIVATE to the platform module (it lives in src/, not include/): the
// definition of PlatformState, shared by the platform's .cpp files. Code
// outside the module only sees the forward declaration in platform.hpp.

#include "engine/platform/sdl_access.hpp"

namespace engine::platform::detail {

// Everything the platform needs to remember between calls.
struct PlatformState {
    bool headless = false;

    // Engine modules that want raw SDL events (carcosa ADR-0013); see sdl_access.hpp.
    SdlEventHook event_hook = nullptr;
    void* event_hook_user_data = nullptr;
};

} // namespace engine::platform::detail
