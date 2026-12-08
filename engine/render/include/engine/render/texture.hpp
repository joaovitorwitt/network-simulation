#pragma once

// Textures: images in GPU memory that shaders sample (read colors from). See
// carcosa ADR-0011.
//
// Pixels are 4 bytes each (red, green, blue, alpha), rows from top to bottom.
// Texture coordinate (0, 0) is the first pixel given, the image's top-left
// corner; (1, 1) is its bottom-right. Loading image files comes later (M6); for
// now textures are made from pixels in memory (font atlases in M4 work that way).

#include <span>

#include "engine/core/types.hpp"
#include "engine/render/context.hpp"
#include "engine/render/gl_handle.hpp"

namespace engine::render {

// How a texture looks when drawn larger or smaller than its pixel size.
enum class TextureFilter : u8 {
    Nearest, // sharp, blocky pixels (pixel art)
    Linear,  // smooth blending between neighboring pixels
};

struct TextureDesc {
    i32 width = 0;
    i32 height = 0;
    std::span<const u8> rgba_pixels; // width * height * 4 bytes
    TextureFilter filter = TextureFilter::Linear;
};

// Owns a texture. Move-only.
struct Texture {
    GlHandle handle;
    i32 width;
    i32 height;
};

[[nodiscard]] Texture create_texture(Context& context, const TextureDesc& desc);

} // namespace engine::render
