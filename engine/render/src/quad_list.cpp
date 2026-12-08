#include "engine/render/quad_list.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "engine/core/types.hpp"
#include "engine/math/vec2.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

namespace {

u8 pack_channel(f32 value) {
    const f32 clamped = std::clamp(value, 0.0f, 1.0f);
    // std::lround rounds to the nearest integer (a plain cast would truncate:
    // 127.9 would become 127).
    return static_cast<u8>(std::lround(clamped * 255.0f));
}

// Adds a quad given its four corners (top-left, top-right, bottom-right,
// bottom-left), merging it into the last batch when the texture matches.
void add_corners(QuadList& list, const std::array<math::Vec2, 4>& corners, math::Vec2 uv_min,
                 math::Vec2 uv_max, math::Vec4 color, const Texture* texture) {
    const std::array<u8, 4> packed = pack_color(color);
    const std::array<math::Vec2, 4> uvs = {
        math::Vec2{uv_min.x, uv_min.y},
        math::Vec2{uv_max.x, uv_min.y},
        math::Vec2{uv_max.x, uv_max.y},
        math::Vec2{uv_min.x, uv_max.y},
    };
    for (std::size_t i = 0; i < VerticesPerQuad; ++i) {
        list.vertices.push_back(QuadVertex{.position = corners[i], .uv = uvs[i], .color = packed});
    }

    if (!list.batches.empty() && list.batches.back().texture == texture) {
        ++list.batches.back().quad_count;
    } else {
        list.batches.push_back(
            QuadBatch{.texture = texture, .first_quad = quad_count(list) - 1, .quad_count = 1});
    }
}

} // namespace

std::array<u8, 4> pack_color(math::Vec4 color) {
    return {
        pack_channel(color.x),
        pack_channel(color.y),
        pack_channel(color.z),
        pack_channel(color.w),
    };
}

u32 quad_count(const QuadList& list) {
    return static_cast<u32>(list.vertices.size() / VerticesPerQuad);
}

void add_quad(QuadList& list, const Quad& quad) {
    const math::Vec2 top_left = quad.position;
    const math::Vec2 bottom_right = quad.position + quad.size;
    add_corners(list,
                {
                    top_left,
                    math::Vec2{bottom_right.x, top_left.y},
                    bottom_right,
                    math::Vec2{top_left.x, bottom_right.y},
                },
                quad.uv_min, quad.uv_max, quad.color, quad.texture);
}

void add_line(QuadList& list, math::Vec2 from, math::Vec2 to, f32 thickness, math::Vec4 color) {
    const math::Vec2 direction = to - from;
    if (math::length(direction) == 0.0f) {
        return;
    }
    // Rotating a direction by 90 degrees: (x, y) -> (-y, x). Scaled to half the
    // thickness, it offsets the line's two long edges to each side.
    const math::Vec2 unit = math::normalized(direction);
    const math::Vec2 side = math::Vec2{-unit.y, unit.x} * (thickness * 0.5f);
    add_corners(list, {from - side, to - side, to + side, from + side}, {0.0f, 0.0f}, {1.0f, 1.0f},
                color, nullptr);
}

void clear(QuadList& list) {
    // clear() keeps the vectors' allocated memory, so the next frame does not
    // allocate again.
    list.vertices.clear();
    list.batches.clear();
}

} // namespace engine::render
