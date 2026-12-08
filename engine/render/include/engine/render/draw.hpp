#pragma once

// Draw calls: ask the GPU to draw triangles with a shader. See carcosa ADR-0011.
//
//     draw_indexed(context, {.shader = &shader, .vertex_array = &vao,
//                            .index_count = 6, .texture = &texture});

#include "engine/core/types.hpp"
#include "engine/render/buffer.hpp"
#include "engine/render/context.hpp"
#include "engine/render/shader.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

struct DrawDesc {
    const Shader* shader = nullptr;
    const VertexArray* vertex_array = nullptr;
    u32 index_count = 0;              // number of indices to read: 3 per triangle
    u32 first_index = 0;              // where in the index buffer to start
    const Texture* texture = nullptr; // optional; bound to texture unit 0
};

// Draws index_count / 3 triangles.
void draw_indexed(Context& context, const DrawDesc& desc);

// Alpha blending: mixes each drawn pixel with what is already on screen,
// according to its alpha (0 = invisible, 1 = opaque). Needed for transparency;
// off by default in OpenGL.
void set_alpha_blending(Context& context, bool enabled);

} // namespace engine::render
