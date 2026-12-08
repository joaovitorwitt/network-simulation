#include "engine/render/texture.hpp"

#include <glad/gl.h>

#include <cstddef>

#include "engine/core/assert.hpp"
#include "engine/render/context.hpp"
#include "engine/render/gl_handle.hpp"

namespace engine::render {

Texture create_texture(Context& context, const TextureDesc& desc) {
    NETSIM_ASSERT(context.handle != nullptr, "create_texture needs a live context");
    NETSIM_ASSERT(desc.width > 0 && desc.height > 0, "the texture size must be positive");
    NETSIM_ASSERT(desc.rgba_pixels.size() == static_cast<std::size_t>(desc.width) *
                                                 static_cast<std::size_t>(desc.height) * 4U,
                  "rgba_pixels must hold width * height * 4 bytes");

    GLuint name = 0;
    glGenTextures(1, &name);
    Texture texture{
        .handle = GlHandle{GlObject::Texture, name},
        .width = desc.width,
        .height = desc.height,
    };

    glBindTexture(GL_TEXTURE_2D, texture.handle.id());
    const GLint filter = desc.filter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    // Coordinates outside 0-1 repeat the edge pixels instead of wrapping around,
    // which avoids colored seams at the borders of sprites.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Copy the pixels to the GPU. RGBA8: 8 bits per channel.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, desc.width, desc.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 desc.rgba_pixels.data());
    return texture;
}

} // namespace engine::render
