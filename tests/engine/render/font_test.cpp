#include <engine/core/file.hpp>
#include <engine/core/result.hpp>
#include <engine/core/types.hpp>
#include <engine/math/vec2.hpp>
#include <engine/platform/paths.hpp>
#include <engine/render/font.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

using engine::f32;
using engine::u32;
using engine::u8;
using engine::render::FontAtlas;
using engine::render::FontLayout;
using engine::render::GlyphQuad;

// Building an atlas and laying out text run on the CPU, so they are tested
// here with the real fonts (copied next to the test executable). Uploading and
// drawing are verified by running hello_text.

namespace {

FontAtlas load_atlas(std::string_view font_file, f32 pixel_height) {
    const engine::core::Result<std::vector<u8>> bytes =
        engine::core::read_file(engine::platform::asset_path(font_file));
    REQUIRE(bytes.has_value());
    engine::core::Result<FontAtlas> atlas =
        engine::render::build_font_atlas(bytes.value(), pixel_height);
    REQUIRE(atlas.has_value());
    return std::move(atlas.value());
}

const engine::render::Glyph& glyph(const FontLayout& layout, u32 code_point) {
    return layout.glyphs[code_point - engine::render::FirstCodePoint];
}

std::vector<GlyphQuad> layout(const FontLayout& font, std::string_view text) {
    std::vector<GlyphQuad> quads;
    engine::render::layout_text(font, text, {0.0f, 0.0f}, quads);
    return quads;
}

} // namespace

TEST_CASE("build_font_atlas rasterizes Latin-1 into a square atlas", "[render][font]") {
    const FontAtlas atlas = load_atlas("fonts/AtkinsonHyperlegible-Regular.ttf", 24.0f);

    CHECK(atlas.width == atlas.height);
    CHECK(atlas.rgba_pixels.size() ==
          static_cast<std::size_t>(atlas.width) * static_cast<std::size_t>(atlas.height) * 4);
    CHECK(atlas.layout.metrics.ascent > 0.0f);
    CHECK(atlas.layout.metrics.descent > 0.0f);
    CHECK(atlas.layout.metrics.line_height >=
          atlas.layout.metrics.ascent + atlas.layout.metrics.descent);

    // A letter has a bitmap; a space has none but still moves the pen.
    CHECK(glyph(atlas.layout, 'A').size.x > 0.0f);
    CHECK(glyph(atlas.layout, ' ').size.x == 0.0f);
    CHECK(glyph(atlas.layout, ' ').advance > 0.0f);
    // An accented letter from Latin-1 is in the atlas too.
    CHECK(glyph(atlas.layout, 0xE7).size.x > 0.0f); // ç
}

TEST_CASE("invalid font data is reported", "[render][font]") {
    const std::vector<u8> not_a_font(64, 0x42);

    CHECK_FALSE(engine::render::build_font_atlas(not_a_font, 24.0f).has_value());
}

TEST_CASE("a monospaced font gives every character the same advance", "[render][font]") {
    const FontAtlas atlas = load_atlas("fonts/JetBrainsMono-Regular.ttf", 20.0f);
    const f32 advance = glyph(atlas.layout, 'i').advance;

    CHECK(glyph(atlas.layout, 'W').advance == advance);
    CHECK(engine::render::measure_text(atlas.layout, "iiii").x == advance * 4.0f);
}

TEST_CASE("layout_text places characters left to right on lines", "[render][font]") {
    const FontAtlas atlas = load_atlas("fonts/JetBrainsMono-Regular.ttf", 20.0f);

    const std::vector<GlyphQuad> one_line = layout(atlas.layout, "ab");
    REQUIRE(one_line.size() == 2);
    CHECK(one_line[1].position.x > one_line[0].position.x);

    // A space adds no quad; '\n' starts a new line one line_height lower.
    const std::vector<GlyphQuad> two_lines = layout(atlas.layout, "a b\na");
    REQUIRE(two_lines.size() == 3);
    CHECK(two_lines[2].position.x == two_lines[0].position.x);
    CHECK(two_lines[2].position.y - two_lines[0].position.y == atlas.layout.metrics.line_height);
}

TEST_CASE("UTF-8 text uses the accented glyphs; unknown characters draw as '?'", "[render][font]") {
    const FontAtlas atlas = load_atlas("fonts/AtkinsonHyperlegible-Regular.ttf", 24.0f);

    const std::vector<GlyphQuad> accented = layout(atlas.layout, "\xC3\xA7"); // "ç", 2 bytes
    REQUIRE(accented.size() == 1);
    CHECK(accented[0].uv_min == glyph(atlas.layout, 0xE7).uv_min);

    const std::vector<GlyphQuad> euro = layout(atlas.layout, "\xE2\x82\xAC"); // outside Latin-1
    REQUIRE(euro.size() == 1);
    CHECK(euro[0].uv_min == glyph(atlas.layout, '?').uv_min);
}

TEST_CASE("measure_text reports the longest line and the total height", "[render][font]") {
    const FontAtlas atlas = load_atlas("fonts/JetBrainsMono-Regular.ttf", 20.0f);
    const engine::render::FontMetrics& m = atlas.layout.metrics;
    const f32 advance = glyph(atlas.layout, 'x').advance;

    const engine::math::Vec2 size = engine::render::measure_text(atlas.layout, "xx\nxxxx\nx");

    CHECK(size.x == advance * 4.0f);
    CHECK(size.y == (2.0f * m.line_height) + m.ascent + m.descent);
    CHECK(engine::render::measure_text(atlas.layout, "") == engine::math::Vec2{0.0f, 0.0f});
}
