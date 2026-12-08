#include "engine/render/camera_2d.hpp"

#include "engine/core/assert.hpp"
#include "engine/math/mat4.hpp"
#include "engine/math/vec2.hpp"

namespace engine::render {

math::Mat4 camera_projection(const Camera2D& camera, math::Vec2 view_size) {
    NETSIM_ASSERT(camera.zoom > 0.0f, "the camera zoom must be positive");
    // At zoom 2 the window shows half as much of the world, so the visible
    // area is the view size divided by the zoom.
    const math::Vec2 visible = view_size / camera.zoom;
    // bottom (larger y) is passed before top: y grows downward (carcosa ADR-0011).
    return math::orthographic(camera.position.x, camera.position.x + visible.x,
                              camera.position.y + visible.y, camera.position.y, -1.0f, 1.0f);
}

math::Vec2 screen_to_world(const Camera2D& camera, math::Vec2 screen) {
    NETSIM_ASSERT(camera.zoom > 0.0f, "the camera zoom must be positive");
    return camera.position + screen / camera.zoom;
}

math::Vec2 world_to_screen(const Camera2D& camera, math::Vec2 world) {
    return (world - camera.position) * camera.zoom;
}

} // namespace engine::render
