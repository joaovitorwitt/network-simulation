#pragma once

// GPU buffers and vertex layouts. See carcosa ADR-0011.
//
// - A vertex buffer holds vertex data (positions, colors, texture coordinates)
//   as raw bytes in GPU memory.
// - An index buffer lists which vertices form each triangle, so shared corners
//   are stored once (a quad: 4 vertices, 6 indices).
// - A vertex array records how to read the vertex buffer: which bytes feed which
//   shader input (`layout(location = N) in ...`), and which index buffer to use.
//
//     struct Vertex { Vec2 position; Vec4 color; };
//     const std::array<Vertex, 3> vertices = {...};
//     Buffer vbo = create_buffer(context, BufferType::Vertex, BufferUsage::Static,
//                                std::as_bytes(std::span{vertices}));

#include <cstddef>
#include <span>

#include "engine/core/types.hpp"
#include "engine/render/context.hpp"
#include "engine/render/gl_handle.hpp"

namespace engine::render {

enum class BufferType : u8 {
    Vertex,
    Index, // u32 indices
};

// A hint to the driver about where to keep the data.
enum class BufferUsage : u8 {
    Static,  // written once, drawn many times (a level's geometry)
    Dynamic, // rewritten often, for example every frame (a batch of sprites)
};

// Owns a GPU buffer. Move-only.
struct Buffer {
    GlHandle handle;
    BufferType type;
    std::size_t size_bytes;
};

// Creates a buffer holding a copy of `data`.
[[nodiscard]] Buffer create_buffer(Context& context, BufferType type, BufferUsage usage,
                                   std::span<const std::byte> data);

// Creates a buffer of `size_bytes` with undefined contents, to be filled later
// with update_buffer.
[[nodiscard]] Buffer create_buffer(Context& context, BufferType type, BufferUsage usage,
                                   std::size_t size_bytes);

// Overwrites part of a buffer, starting `offset_bytes` from its beginning.
void update_buffer(Buffer& buffer, std::size_t offset_bytes, std::span<const std::byte> data);

enum class AttributeType : u8 {
    Float,                  // f32 components
    UnsignedByteNormalized, // u8 components, read by the shader as 0.0-1.0 (compact colors)
};

// One input of the vertex shader, read from every vertex.
struct VertexAttribute {
    u32 location;   // matches `layout(location = N)` in the vertex shader
    u32 components; // 1 to 4 (a Vec2 position has 2)
    AttributeType type;
    u32 offset; // bytes from the start of a vertex; use offsetof(Vertex, field)
};

// Owns a vertex array. Move-only.
struct VertexArray {
    GlHandle handle;
};

// Describes how `vertices` is laid out (`stride` = bytes per vertex, usually
// sizeof(Vertex)) and which index buffer to draw with. The buffers must stay
// alive while the vertex array is used.
[[nodiscard]] VertexArray create_vertex_array(Context& context, const Buffer& vertices,
                                              const Buffer& indices,
                                              std::span<const VertexAttribute> attributes,
                                              u32 stride);

} // namespace engine::render
