#pragma once

// Fonts and text. See carcosa ADR-0012.
//
//     Result<Font> font = load_font_file(context, asset_path("fonts/..."), 24.0f);
//     draw_text(renderer, font.value(), "Ação: 3 pacotes", {20, 20}, white);
//     const Vec2 size = measure_text(font.value().layout, "Centered"); // for alignment
//
// A Font is one typeface at one pixel height: its characters U+0020-U+00FF are
// rasterized into an atlas texture (white, coverage in alpha) when loaded, and
// text is drawn by Renderer2D as one textured quad per character, tinted by the
// draw color. Characters outside that range draw as '?'.
//
// The parts that do not need a GPU (build_font_atlas, layout_text,
// measure_text) are separate so they can be tested anywhere.

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/math/vec2.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/context.hpp"
#include "engine/render/renderer_2d.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

inline constexpr u32 FirstCodePoint = 0x20; // space
inline constexpr u32 LastCodePoint = 0xFF;  // 'ÿ', end of Latin-1
inline constexpr std::size_t GlyphCount = LastCodePoint - FirstCodePoint + 1;

// Where one character is in the atlas and how it sits on a line.
struct Glyph {
    math::Vec2 uv_min; // atlas texture coordinates of its bitmap
    math::Vec2 uv_max;
    math::Vec2 offset; // from the pen position on the baseline to the bitmap's top-left
    math::Vec2 size;   // bitmap size in pixels (0 for a space)
    f32 advance;       // how far the pen moves to the right after it
};

// Vertical measurements, in pixels. The baseline is the line letters sit on.
struct FontMetrics {
    f32 pixel_height; // the requested size
    f32 ascent;       // from the baseline up to the top of the tallest letters
    f32 descent;      // from the baseline down to the bottom of letters like "g" (positive)
    f32 line_height;  // distance between consecutive baselines
};

// Spacing adjustment between two specific characters ("AV" closer together).
struct KerningPair {
    u32 key; // (first code point << 16) | second code point; the list is sorted by key
    f32 amount;
};

// Everything needed to place text, without the texture.
struct FontLayout {
    FontMetrics metrics;
    std::array<Glyph, GlyphCount> glyphs;
    std::vector<KerningPair> kerning;
};

// The CPU result of rasterizing a font: layout plus atlas pixels.
struct FontAtlas {
    FontLayout layout;
    i32 width;
    i32 height;
    std::vector<u8> rgba_pixels;
};

// A font ready to draw: layout plus the atlas uploaded to the GPU. Move-only.
struct Font {
    FontLayout layout;
    Texture texture;
};

// One character's quad, as placed by layout_text.
struct GlyphQuad {
    math::Vec2 position; // top-left
    math::Vec2 size;
    math::Vec2 uv_min;
    math::Vec2 uv_max;
};

// Rasterizes characters U+0020-U+00FF of a TrueType font at `pixel_height`.
// Fails if the data is not a font the rasterizer understands.
[[nodiscard]] core::Result<FontAtlas> build_font_atlas(std::span<const u8> ttf_bytes,
                                                       f32 pixel_height);

// Appends one quad per visible character of `utf8_text` to `out`, with the
// text's top-left corner at `origin`. Handles '\n' and kerning.
void layout_text(const FontLayout& layout, std::string_view utf8_text, math::Vec2 origin,
                 std::vector<GlyphQuad>& out);

// Width (longest line) and height (all lines) of the text, in pixels.
[[nodiscard]] math::Vec2 measure_text(const FontLayout& layout, std::string_view utf8_text);

[[nodiscard]] core::Result<Font> load_font(Context& context, std::span<const u8> ttf_bytes,
                                           f32 pixel_height);

// read_file + load_font; the error message names the file.
[[nodiscard]] core::Result<Font> load_font_file(Context& context, std::string_view utf8_path,
                                                f32 pixel_height);

// Draws text with its top-left corner at `position`, between begin_2d and end_2d.
void draw_text(Renderer2D& renderer, const Font& font, std::string_view utf8_text,
               math::Vec2 position, math::Vec4 color);

} // namespace engine::render
