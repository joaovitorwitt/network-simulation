#pragma once

// Images: decoding PNG files into pixels in memory. See carcosa ADR-0014.
//
//     Result<Image> image = load_png_file(platform::asset_path("images/node.png"));
//     if (!image) { log_error("{}", image.error().message); return; }
//     render::Texture texture = render::create_texture(context, {
//         .width = image.value().width,
//         .height = image.value().height,
//         .rgba_pixels = image.value().rgba_pixels,
//     });
//
// Decoding needs no GPU, so it lives here (and is tested in CI); uploading the
// pixels to the GPU as a texture is render's job.
//
// Only images shipped with the program should be loaded: the decoder (stb_image)
// is not hardened against deliberately malformed files.

#include <span>
#include <string_view>
#include <vector>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"

namespace engine::data {

// An image in memory: 4 bytes per pixel (red, green, blue, alpha; 0-255),
// rows from top to bottom, each row from left to right. Images without
// transparency get alpha 255.
struct Image {
    i32 width = 0;
    i32 height = 0;
    std::vector<u8> rgba_pixels; // width * height * 4 bytes
};

// Decodes a PNG file's bytes. source_name appears in error messages (usually
// the file name).
[[nodiscard]] core::Result<Image> decode_png(std::span<const u8> bytes,
                                             std::string_view source_name);

// read_file + decode_png; source_name is the path.
[[nodiscard]] core::Result<Image> load_png_file(std::string_view utf8_path);

} // namespace engine::data
