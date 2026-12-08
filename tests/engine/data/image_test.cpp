#include <engine/core/file.hpp>
#include <engine/core/result.hpp>
#include <engine/core/types.hpp>
#include <engine/data/image.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

using engine::u8;
using engine::core::Result;
using engine::data::Image;

namespace {

// Tiny PNG files written by a script (zlib and the PNG chunk layout), so the
// expected pixels are known exactly.

// 2 x 2, RGBA: red, green / blue, transparent white.
constexpr std::array<u8, 76> Rgba2x2 = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xB6, 0x0D,
    0x24, 0x00, 0x00, 0x00, 0x13, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0xF8, 0xCF, 0xC0, 0xF0,
    0x1F, 0x0C, 0x81, 0x34, 0x08, 0x30, 0x00, 0x00, 0x48, 0xC9, 0x08, 0xF8, 0xC5, 0x34, 0xFD, 0x05,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

// 1 x 1, RGB without alpha: the color (10, 20, 30).
constexpr std::array<u8, 69> Rgb1x1 = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00,
    0x00, 0x90, 0x77, 0x53, 0xDE, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41, 0x54, 0x78,
    0xDA, 0x63, 0xE0, 0x12, 0x91, 0x03, 0x00, 0x00, 0x68, 0x00, 0x3D, 0x6A, 0xF5, 0x70,
    0x5B, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

} // namespace

TEST_CASE("decode_png returns RGBA pixels, top row first", "[data][image]") {
    const Result<Image> image = engine::data::decode_png(Rgba2x2, "test.png");

    REQUIRE(image.has_value());
    CHECK(image.value().width == 2);
    CHECK(image.value().height == 2);
    const std::vector<u8> expected = {
        255, 0, 0,   255, /**/ 0,   255, 0,   255, // top row: red, green
        0,   0, 255, 255, /**/ 255, 255, 255, 0,   // bottom row: blue, transparent white
    };
    CHECK(image.value().rgba_pixels == expected);
}

TEST_CASE("decode_png gives opaque alpha to images without it", "[data][image]") {
    const Result<Image> image = engine::data::decode_png(Rgb1x1, "test.png");

    REQUIRE(image.has_value());
    CHECK(image.value().rgba_pixels == std::vector<u8>{10, 20, 30, 255});
}

TEST_CASE("decode_png reports data that is not a PNG", "[data][image]") {
    const std::array<u8, 4> not_png = {'J', 'S', 'O', 'N'};

    const Result<Image> image = engine::data::decode_png(not_png, "fake.png");

    REQUIRE(image.has_value() == false);
    CHECK(image.error().message.starts_with("fake.png: could not decode the image"));
}

TEST_CASE("decode_png reports a truncated PNG", "[data][image]") {
    // The first 40 bytes: a valid signature and header, then the data stops.
    const std::span<const u8> truncated = std::span{Rgba2x2}.first(40);

    const Result<Image> image = engine::data::decode_png(truncated, "cut.png");

    REQUIRE(image.has_value() == false);
    CHECK(image.error().message.starts_with("cut.png: could not decode the image"));
}

TEST_CASE("load_png_file reads and decodes a file", "[data][image]") {
    const std::u8string utf8 =
        (std::filesystem::temp_directory_path() / u8"engine_image_test.png").u8string();
    const std::string path{utf8.begin(), utf8.end()};
    REQUIRE(engine::core::write_file(path, Rgba2x2).has_value());

    const Result<Image> image = engine::data::load_png_file(path);

    REQUIRE(image.has_value());
    CHECK(image.value().width == 2);
    std::filesystem::remove(std::filesystem::path{utf8});
}
