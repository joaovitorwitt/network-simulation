#include "engine/render/draw.hpp"

#include <glad/gl.h>

#include <cstdint>

#include "engine/core/assert.hpp"
#include "engine/render/context.hpp"

namespace engine::render {

void draw_indexed(Context& context, const DrawDesc& desc) {
    NETSIM_ASSERT(context.handle != nullptr, "draw_indexed needs a live context");
    const bool has_inputs = desc.shader != nullptr && desc.vertex_array != nullptr;
    NETSIM_ASSERT(has_inputs, "draw_indexed needs a shader and a vertex array");
    if (!has_inputs) {
        return; // in Release builds, where the assertion is compiled out
    }
    NETSIM_ASSERT(desc.index_count % 3 == 0, "draw_indexed draws whole triangles");

    glUseProgram(desc.shader->program.id());
    if (desc.texture != nullptr) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, desc.texture->handle.id());
    }
    glBindVertexArray(desc.vertex_array->handle.id());
    // Indices are u32. As in glVertexAttribPointer, the last argument is a byte
    // offset into the bound index buffer, passed as a pointer.
    const std::uintptr_t offset_bytes = static_cast<std::uintptr_t>(desc.first_index) * 4U;
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(desc.index_count), GL_UNSIGNED_INT,
        // NOLINTNEXTLINE(performance-no-int-to-ptr,cppcoreguidelines-pro-type-reinterpret-cast)
        reinterpret_cast<const void*>(offset_bytes));
    glBindVertexArray(0);
}

void set_alpha_blending(Context& context, bool enabled) {
    NETSIM_ASSERT(context.handle != nullptr, "set_alpha_blending needs a live context");
    if (enabled) {
        glEnable(GL_BLEND);
        // result = source * source_alpha + destination * (1 - source_alpha)
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
}

} // namespace engine::render
