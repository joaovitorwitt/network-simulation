#pragma once

// The platform: the connection to the operating system's windowing and input,
// through SDL3. See carcosa ADR-0010.
//
//     Result<Platform> platform = init_platform({});
//     if (!platform) {
//         log_error("{}", platform.error().message);
//         return 1;
//     }
//     // ... create windows, run the loop ...
//     // When `platform` goes out of scope, SDL is shut down.
//
// Only one Platform may exist at a time. Everything else in this module (windows,
// input) needs it and must be destroyed before it: declare the Platform first in
// main(), so it is destroyed last.

#include <memory>

#include "engine/core/result.hpp"

namespace engine::platform {

namespace detail {

// Defined in platform.cpp; application code never sees its contents. Code that only
// holds a pointer to it does not need the definition.
struct PlatformState;

// Called by std::unique_ptr when the Platform is destroyed: shuts SDL down
// and frees the state. Declared here, defined in platform.cpp.
struct PlatformStateDeleter {
    void operator()(PlatformState* state) const;
};

} // namespace detail

struct PlatformDesc {
    // Use an invisible, in-memory video driver: windows are not shown and need no
    // screen. For automated tests and machines without a display (CI).
    bool headless = false;
};

// Owns the platform. Move-only: copying is impossible because std::unique_ptr
// cannot be copied, and moving transfers ownership.
struct Platform {
    std::unique_ptr<detail::PlatformState, detail::PlatformStateDeleter> state;
};

// Initializes SDL's video and event systems. Fails if SDL cannot initialize
// (for example, no display is available and headless is false).
[[nodiscard]] core::Result<Platform> init_platform(const PlatformDesc& desc);

} // namespace engine::platform
