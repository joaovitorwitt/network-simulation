#pragma once

// The 2D batch renderer: the easy way to draw rectangles, sprites and lines.
// See carcosa ADR-0011.
//
//     Result<Renderer2D> r = create_renderer_2d(context, {});
//     // each frame, between begin_frame/clear and present:
//     begin_2d(r.value(), camera, {width, height});
//     draw_quad(r.value(), {.position = {100, 100}, .size = {50, 50}, .color = red});
//     draw_line(r.value(), {0, 0}, {300, 200}, 3.0f, white);
//     end_2d(r.value());
//
// Draws are collected in a QuadList and sent to the GPU together in end_2d,
// with one draw call per run of quads sharing a texture. Later draws appear on
// top of earlier ones. Alpha blending is on, so colors with alpha < 1 are
// translucent.
//
// Built only on the low layer (shader, buffer, texture, draw).

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/math/mat4.hpp"
#include "engine/math/vec2.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/buffer.hpp"
#include "engine/render/camera_2d.hpp"
#include "engine/render/context.hpp"
#include "engine/render/quad_list.hpp"
#include "engine/render/shader.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

struct Renderer2DDesc {
    // Quads sent to the GPU at once. More quads in one frame still work: the
    // renderer draws whenever this many are waiting. 10'000 quads use 200 KB.
    u32 max_quads = 10'000;
};

// Owns the renderer's GPU resources. Move-only. Declare it after the Context;
// the Context must outlive it.
struct Renderer2D {
    Context* context; // not owned
    u32 max_quads;
    Shader shader;
    Buffer vertices;
    Buffer indices;
    VertexArray vertex_array;
    Texture white; // 1x1 white pixel, used for quads without a texture
    QuadList quads;
    math::Mat4 projection;

    // Statistics since the last begin_2d, for debugging and tuning.
    u32 draw_calls = 0;
    u32 quads_drawn = 0;
};

// Fails only if the built-in shader does not compile, which would mean a
// driver problem.
[[nodiscard]] core::Result<Renderer2D> create_renderer_2d(Context& context,
                                                          const Renderer2DDesc& desc);

// Starts collecting draws seen through `camera` in a view of `view_size`
// screen coordinates (normally the window size).
void begin_2d(Renderer2D& renderer, const Camera2D& camera, math::Vec2 view_size);

void draw_quad(Renderer2D& renderer, const Quad& quad);
void draw_line(Renderer2D& renderer, math::Vec2 from, math::Vec2 to, f32 thickness,
               math::Vec4 color);

// Sends everything collected since begin_2d to the GPU.
void end_2d(Renderer2D& renderer);

} // namespace engine::render
