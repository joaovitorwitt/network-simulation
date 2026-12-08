#include <engine/core/types.hpp>
#include <engine/math/vec2.hpp>
#include <engine/render/quad_list.hpp>
#include <engine/render/texture.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>

using engine::f32;
using engine::u8;
using engine::math::Vec2;
using engine::render::QuadList;

// QuadList is the CPU half of the 2D renderer, so batching can be tested
// without a GPU. Textures here are only used as identities (their addresses);
// they are never sent to OpenGL.

namespace {

bool nearly_equal(Vec2 a, Vec2 b, f32 epsilon = 1e-5f) {
    return std::fabs(a.x - b.x) <= epsilon && std::fabs(a.y - b.y) <= epsilon;
}

} // namespace

TEST_CASE("pack_color converts 0-1 floats to 0-255 bytes", "[render][quad_list]") {
    CHECK(engine::render::pack_color({1.0f, 0.0f, 0.5f, 1.0f}) ==
          std::array<u8, 4>{255, 0, 128, 255});
    // Values outside 0-1 are clamped.
    CHECK(engine::render::pack_color({2.0f, -1.0f, 0.0f, 0.0f}) == std::array<u8, 4>{255, 0, 0, 0});
}

TEST_CASE("add_quad writes four corners clockwise from the top-left", "[render][quad_list]") {
    QuadList list;

    engine::render::add_quad(list, {.position = {10.0f, 20.0f}, .size = {30.0f, 40.0f}});

    REQUIRE(list.vertices.size() == 4);
    CHECK(list.vertices[0].position == Vec2{10.0f, 20.0f});
    CHECK(list.vertices[1].position == Vec2{40.0f, 20.0f});
    CHECK(list.vertices[2].position == Vec2{40.0f, 60.0f});
    CHECK(list.vertices[3].position == Vec2{10.0f, 60.0f});
    // Texture coordinates follow the corners: (0, 0) top-left, (1, 1) bottom-right.
    CHECK(list.vertices[0].uv == Vec2{0.0f, 0.0f});
    CHECK(list.vertices[2].uv == Vec2{1.0f, 1.0f});
    CHECK(list.vertices[0].color == std::array<u8, 4>{255, 255, 255, 255});
}

TEST_CASE("consecutive quads with the same texture share a batch", "[render][quad_list]") {
    QuadList list;
    const engine::render::Texture* no_texture = nullptr;

    engine::render::add_quad(list, {.position = {0.0f, 0.0f}, .size = {1.0f, 1.0f}});
    engine::render::add_quad(list, {.position = {2.0f, 0.0f}, .size = {1.0f, 1.0f}});
    engine::render::add_line(list, {0.0f, 5.0f}, {10.0f, 5.0f}, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f});

    CHECK(engine::render::quad_count(list) == 3);
    REQUIRE(list.batches.size() == 1);
    CHECK(list.batches[0].texture == no_texture);
    CHECK(list.batches[0].first_quad == 0);
    CHECK(list.batches[0].quad_count == 3);
}

TEST_CASE("changing texture starts a new batch", "[render][quad_list]") {
    QuadList list;
    // Two distinct Texture objects; only their addresses matter here.
    const engine::render::Texture a{};
    const engine::render::Texture b{};

    engine::render::add_quad(list, {.position = {0.0f, 0.0f}, .size = {1.0f, 1.0f}, .texture = &a});
    engine::render::add_quad(list, {.position = {0.0f, 0.0f}, .size = {1.0f, 1.0f}, .texture = &a});
    engine::render::add_quad(list, {.position = {0.0f, 0.0f}, .size = {1.0f, 1.0f}, .texture = &b});
    engine::render::add_quad(list, {.position = {0.0f, 0.0f}, .size = {1.0f, 1.0f}, .texture = &a});

    REQUIRE(list.batches.size() == 3);
    CHECK(list.batches[0].texture == &a);
    CHECK(list.batches[0].quad_count == 2);
    CHECK(list.batches[1].texture == &b);
    CHECK(list.batches[1].first_quad == 2);
    CHECK(list.batches[2].texture == &a);
    CHECK(list.batches[2].first_quad == 3);
}

TEST_CASE("add_line builds a quad around the segment", "[render][quad_list]") {
    QuadList list;

    // A horizontal line 4 units thick: its edges are 2 units above and below.
    engine::render::add_line(list, {0.0f, 10.0f}, {100.0f, 10.0f}, 4.0f, {1.0f, 1.0f, 1.0f, 1.0f});

    REQUIRE(list.vertices.size() == 4);
    CHECK(nearly_equal(list.vertices[0].position, {0.0f, 8.0f}));
    CHECK(nearly_equal(list.vertices[1].position, {100.0f, 8.0f}));
    CHECK(nearly_equal(list.vertices[2].position, {100.0f, 12.0f}));
    CHECK(nearly_equal(list.vertices[3].position, {0.0f, 12.0f}));
}

TEST_CASE("a zero-length line adds nothing", "[render][quad_list]") {
    QuadList list;

    engine::render::add_line(list, {5.0f, 5.0f}, {5.0f, 5.0f}, 2.0f, {1.0f, 1.0f, 1.0f, 1.0f});

    CHECK(list.vertices.empty());
    CHECK(list.batches.empty());
}

TEST_CASE("clear empties the list", "[render][quad_list]") {
    QuadList list;
    engine::render::add_quad(list, {.position = {0.0f, 0.0f}, .size = {1.0f, 1.0f}});

    engine::render::clear(list);

    CHECK(engine::render::quad_count(list) == 0);
    CHECK(list.batches.empty());
}
