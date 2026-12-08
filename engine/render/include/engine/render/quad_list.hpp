#pragma once

// QuadList: the CPU half of the 2D batch renderer (carcosa ADR-0011). It turns quads
// and lines into vertex data and groups consecutive quads that use the same
// texture into batches; each batch becomes one draw call. Renderer2D uploads
// and draws it.
//
// No OpenGL here, so batching is fully unit-tested.

#include <array>
#include <cstddef>
#include <vector>

#include "engine/core/types.hpp"
#include "engine/math/vec2.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

// A filled rectangle, axis-aligned.
struct Quad {
    math::Vec2 position;                      // top-left corner, in world coordinates
    math::Vec2 size;                          // width and height
    math::Vec4 color{1.0f, 1.0f, 1.0f, 1.0f}; // multiplied with the texture's color
    const Texture* texture = nullptr;         // nullptr: plain color
    math::Vec2 uv_min{0.0f, 0.0f};            // texture coordinate at the top-left corner
    math::Vec2 uv_max{1.0f, 1.0f};            // texture coordinate at the bottom-right corner
};

// The vertex format of the 2D renderer: 20 bytes per vertex.
struct QuadVertex {
    math::Vec2 position;
    math::Vec2 uv;
    std::array<u8, 4> color; // RGBA, 0-255 (the shader reads 0.0-1.0)
};

// Consecutive quads drawn with the same texture.
struct QuadBatch {
    const Texture* texture; // nullptr: plain color
    u32 first_quad;
    u32 quad_count;
};

struct QuadList {
    std::vector<QuadVertex> vertices; // 4 per quad: top-left, top-right, bottom-right, bottom-left
    std::vector<QuadBatch> batches;
};

// Each quad uses 4 vertices and 6 indices (two triangles: 0-1-2 and 0-2-3).
inline constexpr std::size_t VerticesPerQuad = 4;
inline constexpr std::size_t IndicesPerQuad = 6;

// A color from 0.0-1.0 floats to 0-255 bytes, rounding to nearest and
// clamping values outside 0-1.
[[nodiscard]] std::array<u8, 4> pack_color(math::Vec4 color);

[[nodiscard]] u32 quad_count(const QuadList& list);

void add_quad(QuadList& list, const Quad& quad);

// A line of the given thickness, as a quad rotated to point from `from` to `to`.
// A zero-length line adds nothing.
void add_line(QuadList& list, math::Vec2 from, math::Vec2 to, f32 thickness, math::Vec4 color);

// Empties the list, keeping its memory for the next frame.
void clear(QuadList& list);

} // namespace engine::render
