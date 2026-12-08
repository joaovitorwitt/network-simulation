#include "engine/render/buffer.hpp"

#include <glad/gl.h>

#include <cstddef>
#include <cstdint>
#include <span>

#include "engine/core/assert.hpp"
#include "engine/core/types.hpp"
#include "engine/render/context.hpp"
#include "engine/render/gl_handle.hpp"

namespace engine::render {

namespace {

GLenum gl_target(BufferType type) {
    return type == BufferType::Vertex ? GL_ARRAY_BUFFER : GL_ELEMENT_ARRAY_BUFFER;
}

GLenum gl_usage(BufferUsage usage) {
    return usage == BufferUsage::Static ? GL_STATIC_DRAW : GL_DYNAMIC_DRAW;
}

// Binding an index buffer while a vertex array is bound would attach it to that
// vertex array. Unbinding the vertex array first keeps buffer work from
// changing vertex arrays by accident.
void bind_for_upload(const Buffer& buffer) {
    if (buffer.type == BufferType::Index) {
        glBindVertexArray(0);
    }
    glBindBuffer(gl_target(buffer.type), buffer.handle.id());
}

// OpenGL takes sizes and offsets as signed integers (GLsizeiptr, GLintptr).
GLsizeiptr gl_size(std::size_t bytes) {
    return static_cast<GLsizeiptr>(bytes);
}

Buffer create_buffer_with(BufferType type, BufferUsage usage, std::size_t size_bytes,
                          const void* data) {
    GLuint name = 0;
    glGenBuffers(1, &name);
    Buffer buffer{
        .handle = GlHandle{GlObject::Buffer, name},
        .type = type,
        .size_bytes = size_bytes,
    };
    bind_for_upload(buffer);
    // Allocates GPU memory and, when data is not null, copies it there.
    glBufferData(gl_target(type), gl_size(size_bytes), data, gl_usage(usage));
    return buffer;
}

} // namespace

Buffer create_buffer(Context& context, BufferType type, BufferUsage usage,
                     std::span<const std::byte> data) {
    NETSIM_ASSERT(context.handle != nullptr, "create_buffer needs a live context");
    return create_buffer_with(type, usage, data.size(), data.data());
}

Buffer create_buffer(Context& context, BufferType type, BufferUsage usage, std::size_t size_bytes) {
    NETSIM_ASSERT(context.handle != nullptr, "create_buffer needs a live context");
    return create_buffer_with(type, usage, size_bytes, nullptr);
}

void update_buffer(Buffer& buffer, std::size_t offset_bytes, std::span<const std::byte> data) {
    NETSIM_ASSERT(offset_bytes + data.size() <= buffer.size_bytes,
                  "update_buffer would write past the end of the buffer");
    bind_for_upload(buffer);
    glBufferSubData(gl_target(buffer.type), static_cast<GLintptr>(offset_bytes),
                    gl_size(data.size()), data.data());
}

VertexArray create_vertex_array(Context& context, const Buffer& vertices, const Buffer& indices,
                                std::span<const VertexAttribute> attributes, u32 stride) {
    NETSIM_ASSERT(context.handle != nullptr, "create_vertex_array needs a live context");
    NETSIM_ASSERT(vertices.type == BufferType::Vertex, "vertices must be a vertex buffer");
    NETSIM_ASSERT(indices.type == BufferType::Index, "indices must be an index buffer");

    GLuint name = 0;
    glGenVertexArrays(1, &name);
    VertexArray vertex_array{.handle = GlHandle{GlObject::VertexArray, name}};

    // While the vertex array is bound, the calls below are recorded in it.
    glBindVertexArray(vertex_array.handle.id());
    glBindBuffer(GL_ARRAY_BUFFER, vertices.handle.id());
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices.handle.id());

    for (const VertexAttribute& attribute : attributes) {
        NETSIM_ASSERT(attribute.components >= 1 && attribute.components <= 4,
                      "a vertex attribute has 1 to 4 components");
        NETSIM_ASSERT(attribute.offset < stride, "the attribute offset must be inside a vertex");
        const bool is_float = attribute.type == AttributeType::Float;
        glEnableVertexAttribArray(attribute.location);
        glVertexAttribPointer(
            attribute.location, static_cast<GLint>(attribute.components),
            is_float ? GL_FLOAT : GL_UNSIGNED_BYTE,
            // Normalized: u8 values 0-255 reach the shader as 0.0-1.0.
            is_float ? GL_FALSE : GL_TRUE, static_cast<GLsizei>(stride),
            // An old OpenGL convention: with a buffer bound, this "pointer"
            // argument is really a byte offset into the buffer.
            // NOLINTNEXTLINE(performance-no-int-to-ptr,cppcoreguidelines-pro-type-reinterpret-cast)
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(attribute.offset)));
    }

    glBindVertexArray(0);
    return vertex_array;
}

} // namespace engine::render
