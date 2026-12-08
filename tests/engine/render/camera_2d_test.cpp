#include <engine/math/mat4.hpp>
#include <engine/math/vec2.hpp>
#include <engine/math/vec4.hpp>
#include <engine/render/camera_2d.hpp>

#include <catch2/catch_test_macros.hpp>

using engine::math::Vec2;
using engine::math::Vec4;
using engine::render::Camera2D;

// Values are chosen to be exact in floating point, so == is safe.

TEST_CASE("the default camera shows screen coordinates as they are", "[render][camera]") {
    const Camera2D camera{};
    const engine::math::Mat4 projection =
        engine::render::camera_projection(camera, {800.0f, 600.0f});

    // Top-left of the window is clip-space (-1, 1); bottom-right is (1, -1).
    CHECK(projection * Vec4{0.0f, 0.0f, 0.0f, 1.0f} == Vec4{-1.0f, 1.0f, 0.0f, 1.0f});
    CHECK(projection * Vec4{800.0f, 600.0f, 0.0f, 1.0f} == Vec4{1.0f, -1.0f, 0.0f, 1.0f});
    CHECK(engine::render::screen_to_world(camera, {123.0f, 45.0f}) == Vec2{123.0f, 45.0f});
}

TEST_CASE("moving the camera scrolls the world", "[render][camera]") {
    const Camera2D camera{.position = {100.0f, 50.0f}};

    // The world point at the camera position appears at the window's top-left.
    CHECK(engine::render::world_to_screen(camera, {100.0f, 50.0f}) == Vec2{0.0f, 0.0f});
    CHECK(engine::render::screen_to_world(camera, {0.0f, 0.0f}) == Vec2{100.0f, 50.0f});
}

TEST_CASE("zoom enlarges the world on screen", "[render][camera]") {
    const Camera2D camera{.position = {0.0f, 0.0f}, .zoom = 2.0f};

    // At zoom 2, a world distance of 10 covers 20 screen units.
    CHECK(engine::render::world_to_screen(camera, {10.0f, 10.0f}) == Vec2{20.0f, 20.0f});
    // The mouse at screen (400, 300) points at world (200, 150).
    CHECK(engine::render::screen_to_world(camera, {400.0f, 300.0f}) == Vec2{200.0f, 150.0f});

    // An 800x600 view at zoom 2 shows the world from (0, 0) to (400, 300).
    const engine::math::Mat4 projection =
        engine::render::camera_projection(camera, {800.0f, 600.0f});
    CHECK(projection * Vec4{400.0f, 300.0f, 0.0f, 1.0f} == Vec4{1.0f, -1.0f, 0.0f, 1.0f});
}

TEST_CASE("screen_to_world and world_to_screen are inverses", "[render][camera]") {
    const Camera2D camera{.position = {-30.0f, 12.5f}, .zoom = 4.0f};
    const Vec2 screen{256.0f, 128.0f};

    CHECK(engine::render::world_to_screen(
              camera, engine::render::screen_to_world(camera, screen)) == screen);
}
