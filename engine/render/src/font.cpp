#include "engine/render/font.hpp"

#include <stb_truetype.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/assert.hpp"
#include "engine/core/file.hpp"
#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/core/utf8.hpp"
#include "engine/math/vec2.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/context.hpp"
#include "engine/render/quad_list.hpp"
#include "engine/render/renderer_2d.hpp"
#include "engine/render/texture.hpp"

namespace engine::render {

namespace {

constexpr i32 InitialAtlasSize = 256;
constexpr i32 MaxAtlasSize = 4096;

u32 kerning_key(u32 first, u32 second) {
    return (first << 16U) | second;
}

f32 kerning_between(const FontLayout& layout, u32 first, u32 second) {
    const u32 key = kerning_key(first, second);
    // The list is sorted by key, so a binary search finds the pair (if any).
    // &KerningPair::key is a "projection": compare the pairs by their key field.
    const auto found = std::ranges::lower_bound(layout.kerning, key, {}, &KerningPair::key);
    return found != layout.kerning.end() && found->key == key ? found->amount : 0.0f;
}

// Code points the atlas does not contain are drawn as '?'.
u32 drawable(u32 code_point) {
    return code_point >= FirstCodePoint && code_point <= LastCodePoint ? code_point : u32{'?'};
}

const Glyph& glyph_for(const FontLayout& layout, u32 code_point) {
    return layout.glyphs[code_point - FirstCodePoint];
}

// Packs the glyphs into a single-channel bitmap of the given size. Returns false
// if they do not fit.
bool pack_glyphs(std::span<const u8> ttf_bytes, f32 pixel_height, i32 size,
                 std::vector<u8>& coverage, std::array<stbtt_packedchar, GlyphCount>& packed) {
    coverage.assign(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), 0);
    stbtt_pack_context context{};
    // Padding 1: one empty pixel between glyphs, so linear filtering does not
    // bleed a neighbor's edge into a glyph.
    if (stbtt_PackBegin(&context, coverage.data(), size, size, 0, 1, nullptr) == 0) {
        return false;
    }
    stbtt_PackSetOversampling(&context, 1, 1);
    const int fitted = stbtt_PackFontRange(&context, ttf_bytes.data(), 0, pixel_height,
                                           static_cast<int>(FirstCodePoint),
                                           static_cast<int>(GlyphCount), packed.data());
    stbtt_PackEnd(&context);
    return fitted != 0;
}

} // namespace

core::Result<FontAtlas> build_font_atlas(std::span<const u8> ttf_bytes, f32 pixel_height) {
    NETSIM_ASSERT(pixel_height > 0.0f, "the font size must be positive");

    stbtt_fontinfo info{};
    const int offset = stbtt_GetFontOffsetForIndex(ttf_bytes.data(), 0);
    if (offset < 0 || stbtt_InitFont(&info, ttf_bytes.data(), offset) == 0) {
        return core::Error{"not a TrueType font the rasterizer can read"};
    }

    // Font files measure in "font units"; scale converts them to pixels.
    const f32 scale = stbtt_ScaleForPixelHeight(&info, pixel_height);
    int ascent = 0;
    int descent = 0; // negative: below the baseline
    int line_gap = 0;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &line_gap);

    // Try a small atlas first and double it until every glyph fits.
    std::vector<u8> coverage;
    std::array<stbtt_packedchar, GlyphCount> packed{};
    i32 size = InitialAtlasSize;
    while (!pack_glyphs(ttf_bytes, pixel_height, size, coverage, packed)) {
        size *= 2;
        if (size > MaxAtlasSize) {
            return core::Error{
                std::format("font size {} is too large for the atlas", pixel_height),
            };
        }
    }

    FontAtlas atlas{};
    atlas.width = size;
    atlas.height = size;
    atlas.layout.metrics = FontMetrics{
        .pixel_height = pixel_height,
        .ascent = static_cast<f32>(ascent) * scale,
        .descent = static_cast<f32>(-descent) * scale,
        .line_height = static_cast<f32>(ascent - descent + line_gap) * scale,
    };

    for (std::size_t i = 0; i < GlyphCount; ++i) {
        // stb computes the quad of glyph i drawn with the pen at (0, 0) on the
        // baseline, in y-down coordinates like ours, and advances pen_x.
        f32 pen_x = 0.0f;
        f32 pen_y = 0.0f;
        stbtt_aligned_quad quad{};
        stbtt_GetPackedQuad(packed.data(), size, size, static_cast<int>(i), &pen_x, &pen_y, &quad,
                            0);
        atlas.layout.glyphs[i] = Glyph{
            .uv_min = {quad.s0, quad.t0},
            .uv_max = {quad.s1, quad.t1},
            .offset = {quad.x0, quad.y0},
            .size = {quad.x1 - quad.x0, quad.y1 - quad.y0},
            .advance = pen_x,
        };
    }

    // Kerning for every pair of characters in the atlas; most pairs have none,
    // so only the others are kept. Generated in increasing key order, so the
    // list is already sorted for kerning_between's binary search.
    for (u32 first = FirstCodePoint; first <= LastCodePoint; ++first) {
        for (u32 second = FirstCodePoint; second <= LastCodePoint; ++second) {
            const int amount = stbtt_GetCodepointKernAdvance(&info, static_cast<int>(first),
                                                             static_cast<int>(second));
            if (amount != 0) {
                atlas.layout.kerning.push_back(KerningPair{
                    .key = kerning_key(first, second),
                    .amount = static_cast<f32>(amount) * scale,
                });
            }
        }
    }

    // Expand coverage to RGBA: white everywhere, coverage in alpha. Drawing with
    // a color then tints the text, and alpha blending smooths its edges.
    atlas.rgba_pixels.resize(coverage.size() * 4);
    for (std::size_t i = 0; i < coverage.size(); ++i) {
        atlas.rgba_pixels[(i * 4) + 0] = 255;
        atlas.rgba_pixels[(i * 4) + 1] = 255;
        atlas.rgba_pixels[(i * 4) + 2] = 255;
        atlas.rgba_pixels[(i * 4) + 3] = coverage[i];
    }
    return atlas;
}

void layout_text(const FontLayout& layout, std::string_view utf8_text, math::Vec2 origin,
                 std::vector<GlyphQuad>& out) {
    f32 pen_x = origin.x;
    f32 baseline = origin.y + layout.metrics.ascent;
    u32 previous = 0;
    std::size_t index = 0;
    while (index < utf8_text.size()) {
        const u32 decoded = core::decode_utf8(utf8_text, index);
        if (decoded == '\n') {
            pen_x = origin.x;
            baseline += layout.metrics.line_height;
            previous = 0;
            continue;
        }
        if (decoded == '\r') {
            continue; // Windows line endings: the '\n' that follows does the work
        }
        const u32 code_point = drawable(decoded);
        if (previous != 0) {
            pen_x += kerning_between(layout, previous, code_point);
        }
        const Glyph& glyph = glyph_for(layout, code_point);
        if (glyph.size.x > 0.0f && glyph.size.y > 0.0f) {
            // Whole pixels: the bitmaps were rasterized for pixel-aligned
            // positions, and in-between positions look blurry.
            out.push_back(GlyphQuad{
                .position =
                    {
                        std::round(pen_x + glyph.offset.x),
                        std::round(baseline + glyph.offset.y),
                    },
                .size = glyph.size,
                .uv_min = glyph.uv_min,
                .uv_max = glyph.uv_max,
            });
        }
        pen_x += glyph.advance;
        previous = code_point;
    }
}

math::Vec2 measure_text(const FontLayout& layout, std::string_view utf8_text) {
    if (utf8_text.empty()) {
        return {0.0f, 0.0f};
    }
    f32 line_width = 0.0f;
    f32 widest = 0.0f;
    u32 lines = 1;
    u32 previous = 0;
    std::size_t index = 0;
    while (index < utf8_text.size()) {
        const u32 decoded = core::decode_utf8(utf8_text, index);
        if (decoded == '\n') {
            widest = std::max(widest, line_width);
            line_width = 0.0f;
            ++lines;
            previous = 0;
            continue;
        }
        if (decoded == '\r') {
            continue;
        }
        const u32 code_point = drawable(decoded);
        if (previous != 0) {
            line_width += kerning_between(layout, previous, code_point);
        }
        line_width += glyph_for(layout, code_point).advance;
        previous = code_point;
    }
    widest = std::max(widest, line_width);
    const FontMetrics& m = layout.metrics;
    return {widest, (static_cast<f32>(lines - 1) * m.line_height) + m.ascent + m.descent};
}

core::Result<Font> load_font(Context& context, std::span<const u8> ttf_bytes, f32 pixel_height) {
    core::Result<FontAtlas> atlas = build_font_atlas(ttf_bytes, pixel_height);
    if (!atlas) {
        return atlas.error();
    }
    Texture texture = create_texture(context, {
                                                  .width = atlas.value().width,
                                                  .height = atlas.value().height,
                                                  .rgba_pixels = atlas.value().rgba_pixels,
                                                  .filter = TextureFilter::Linear,
                                              });
    // The pixels now live on the GPU; only the layout is kept on the CPU.
    return Font{.layout = std::move(atlas.value().layout), .texture = std::move(texture)};
}

core::Result<Font> load_font_file(Context& context, std::string_view utf8_path, f32 pixel_height) {
    const core::Result<std::vector<u8>> bytes = core::read_file(utf8_path);
    if (!bytes) {
        return bytes.error();
    }
    core::Result<Font> font = load_font(context, bytes.value(), pixel_height);
    if (!font) {
        return core::Error{std::format("{}: {}", utf8_path, font.error().message)};
    }
    return font;
}

void draw_text(Renderer2D& renderer, const Font& font, std::string_view utf8_text,
               math::Vec2 position, math::Vec4 color) {
    std::vector<GlyphQuad> quads;
    layout_text(font.layout, utf8_text, position, quads);
    for (const GlyphQuad& quad : quads) {
        draw_quad(renderer, Quad{
                                .position = quad.position,
                                .size = quad.size,
                                .color = color,
                                .texture = &font.texture,
                                .uv_min = quad.uv_min,
                                .uv_max = quad.uv_max,
                            });
    }
}

} // namespace engine::render
