#include "engine/render/renderer_2d.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <utility> // IWYU pragma: keep (std::move; MSVC's library also declares it elsewhere)
#include <vector>

#include "engine/core/assert.hpp"
#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/math/mat4.hpp"
#include "engine/math/vec2.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/buffer.hpp"
#include "engine/render/camera_2d.hpp"
#include "engine/render/context.hpp"
#include "engine/render/draw.hpp"
#include "engine/render/quad_list.hpp"
#include "engine/render/shader.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

namespace {

constexpr const char* VertexSource = R"(
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;

uniform mat4 u_projection;

out vec2 v_uv;
out vec4 v_color;

void main() {
    v_uv = a_uv;
    v_color = a_color;
    gl_Position = u_projection * vec4(a_position, 0.0, 1.0);
}
)";

constexpr const char* FragmentSource = R"(
in vec2 v_uv;
in vec4 v_color;

uniform sampler2D u_texture;

out vec4 frag_color;

void main() {
    frag_color = v_color * texture(u_texture, v_uv);
}
)";

constexpr std::array<VertexAttribute, 3> Attributes = {
    {
        {
            .location = 0,
            .components = 2,
            .type = AttributeType::Float,
            .offset = offsetof(QuadVertex, position),
        },
        {
            .location = 1,
            .components = 2,
            .type = AttributeType::Float,
            .offset = offsetof(QuadVertex, uv),
        },
        {
            .location = 2,
            .components = 4,
            .type = AttributeType::UnsignedByteNormalized,
            .offset = offsetof(QuadVertex, color),
        },
    },
};

// The index buffer never changes: quad i uses vertices 4i to 4i+3 as the two
// triangles (0, 1, 2) and (0, 2, 3).
std::vector<u32> make_quad_indices(u32 max_quads) {
    std::vector<u32> indices;
    indices.reserve(static_cast<std::size_t>(max_quads) * IndicesPerQuad);
    for (u32 quad = 0; quad < max_quads; ++quad) {
        const u32 first = quad * 4;
        for (const u32 corner : {0U, 1U, 2U, 0U, 2U, 3U}) {
            indices.push_back(first + corner);
        }
    }
    return indices;
}

// Uploads the collected quads and draws each batch, then empties the list.
void flush(Renderer2D& renderer) {
    if (renderer.quads.vertices.empty()) {
        return;
    }
    update_buffer(renderer.vertices, 0, std::as_bytes(std::span{renderer.quads.vertices}));
    set_uniform(renderer.shader, "u_projection", renderer.projection);
    renderer.quads_drawn += quad_count(renderer.quads);
    for (const QuadBatch& batch : renderer.quads.batches) {
        ++renderer.draw_calls;
        draw_indexed(*renderer.context,
                     {
                         .shader = &renderer.shader,
                         .vertex_array = &renderer.vertex_array,
                         .index_count = batch.quad_count * static_cast<u32>(IndicesPerQuad),
                         .first_index = batch.first_quad * static_cast<u32>(IndicesPerQuad),
                         .texture = batch.texture != nullptr ? batch.texture : &renderer.white,
                     });
    }
    clear(renderer.quads);
}

} // namespace

core::Result<Renderer2D> create_renderer_2d(Context& context, const Renderer2DDesc& desc) {
    NETSIM_ASSERT(desc.max_quads > 0, "max_quads must be positive");

    core::Result<Shader> shader = create_shader(context, VertexSource, FragmentSource);
    if (!shader) {
        return shader.error();
    }

    // Not const: they are moved into the Renderer2D below, and moving from a
    // const object would copy (these types cannot be copied). clang-tidy does
    // not see std::move as a change, so it suggests const.
    // NOLINTBEGIN(misc-const-correctness)
    Buffer vertices = create_buffer(context, BufferType::Vertex, BufferUsage::Dynamic,
                                    static_cast<std::size_t>(desc.max_quads) * VerticesPerQuad *
                                        sizeof(QuadVertex));
    const std::vector<u32> index_data = make_quad_indices(desc.max_quads);
    Buffer indices = create_buffer(context, BufferType::Index, BufferUsage::Static,
                                   std::as_bytes(std::span{index_data}));
    VertexArray vertex_array =
        create_vertex_array(context, vertices, indices, Attributes, sizeof(QuadVertex));

    constexpr std::array<u8, 4> WhitePixel = {255, 255, 255, 255};
    Texture white = create_texture(context, {.width = 1, .height = 1, .rgba_pixels = WhitePixel});
    // NOLINTEND(misc-const-correctness)

    set_uniform(shader.value(), "u_texture", 0);

    return Renderer2D{
        .context = &context,
        .max_quads = desc.max_quads,
        .shader = std::move(shader.value()),
        .vertices = std::move(vertices),
        .indices = std::move(indices),
        .vertex_array = std::move(vertex_array),
        .white = std::move(white),
        // clang-tidy 23 reads the "," after an empty "{}" as a trailing comma inside it.
        .quads = {}, // NOLINT(readability-trailing-comma)
        .projection = math::identity(),
        .draw_calls = 0,
        .quads_drawn = 0,
    };
}

void begin_2d(Renderer2D& renderer, const Camera2D& camera, math::Vec2 view_size) {
    clear(renderer.quads);
    renderer.draw_calls = 0;
    renderer.quads_drawn = 0;
    renderer.projection = camera_projection(camera, view_size);
    set_alpha_blending(*renderer.context, true);
}

void draw_quad(Renderer2D& renderer, const Quad& quad) {
    if (quad_count(renderer.quads) == renderer.max_quads) {
        flush(renderer);
    }
    add_quad(renderer.quads, quad);
}

void draw_line(Renderer2D& renderer, math::Vec2 from, math::Vec2 to, f32 thickness,
               math::Vec4 color) {
    if (quad_count(renderer.quads) == renderer.max_quads) {
        flush(renderer);
    }
    add_line(renderer.quads, from, to, thickness, color);
}

void end_2d(Renderer2D& renderer) {
    flush(renderer);
}

} // namespace engine::render
