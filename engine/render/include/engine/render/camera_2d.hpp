#pragma once

// 2D camera: which part of the world is visible. See carcosa ADR-0011.
//
// World coordinates use the same convention as the screen: origin at the
// top-left, y growing downward. With the default camera (position {0, 0},
// zoom 1), one world unit is one screen coordinate and the world's origin is
// the window's top-left corner.
//
// Pure math (no OpenGL), so it is fully unit-tested.

#include "engine/core/types.hpp"
#include "engine/math/mat4.hpp"
#include "engine/math/vec2.hpp"

namespace engine::render {

struct Camera2D {
    math::Vec2 position{0.0f, 0.0f}; // world point shown at the window's top-left corner
    f32 zoom = 1.0f;                 // 2 = everything twice as large; must be positive
};

// The projection matrix for a view of `view_size` screen coordinates (usually
// the window size): maps the visible part of the world to OpenGL's clip space.
[[nodiscard]] math::Mat4 camera_projection(const Camera2D& camera, math::Vec2 view_size);

// Converts a screen position (for example the mouse) to the world position under
// it, and back.
[[nodiscard]] math::Vec2 screen_to_world(const Camera2D& camera, math::Vec2 screen);
[[nodiscard]] math::Vec2 world_to_screen(const Camera2D& camera, math::Vec2 world);

} // namespace engine::render
