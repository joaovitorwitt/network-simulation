#include <engine/math/mat4.hpp>
#include <engine/math/vec3.hpp>
#include <engine/math/vec4.hpp>

#include <catch2/catch_test_macros.hpp>

using engine::math::Mat4;
using engine::math::Vec3;
using engine::math::Vec4;

// The values below are exact in floating point (small integers, halves), so
// == comparisons are safe.

TEST_CASE("Mat4 stores elements column by column", "[math][mat4]") {
    Mat4 m{};
    engine::math::set(m, 3, 1, 7.0f); // column 3, row 1

    CHECK(m.elements[13] == 7.0f); // 3 * 4 + 1
    CHECK(engine::math::at(m, 3, 1) == 7.0f);
}

TEST_CASE("the identity matrix changes nothing", "[math][mat4]") {
    const Mat4 id = engine::math::identity();
    const Vec4 v{1.0f, 2.0f, 3.0f, 1.0f};

    CHECK(id * v == v);
    const Mat4 t = engine::math::translation({1.0f, 2.0f, 3.0f});
    CHECK(id * t == t);
    CHECK(t * id == t);
}

TEST_CASE("translation moves points but not directions", "[math][mat4]") {
    const Mat4 t = engine::math::translation({10.0f, 20.0f, 30.0f});

    // w = 1: a point.
    CHECK(t * Vec4{1.0f, 2.0f, 3.0f, 1.0f} == Vec4{11.0f, 22.0f, 33.0f, 1.0f});
    // w = 0: a direction, which has no position to move.
    CHECK(t * Vec4{1.0f, 2.0f, 3.0f, 0.0f} == Vec4{1.0f, 2.0f, 3.0f, 0.0f});
}

TEST_CASE("scale multiplies each axis", "[math][mat4]") {
    const Mat4 s = engine::math::scale({2.0f, 3.0f, 4.0f});

    CHECK(s * Vec4{1.0f, 1.0f, 1.0f, 1.0f} == Vec4{2.0f, 3.0f, 4.0f, 1.0f});
}

TEST_CASE("a * b applies b first", "[math][mat4]") {
    const Mat4 move = engine::math::translation({10.0f, 0.0f, 0.0f});
    const Mat4 grow = engine::math::scale({2.0f, 2.0f, 2.0f});
    const Vec4 point{1.0f, 0.0f, 0.0f, 1.0f};

    // Scale first (1 -> 2), then move (2 -> 12).
    CHECK((move * grow) * point == Vec4{12.0f, 0.0f, 0.0f, 1.0f});
    // Move first (1 -> 11), then scale (11 -> 22).
    CHECK((grow * move) * point == Vec4{22.0f, 0.0f, 0.0f, 1.0f});
}

TEST_CASE("orthographic maps screen corners to clip space with y flipped", "[math][mat4]") {
    // A 800x600 screen with the origin at the top-left and y growing downward.
    const Mat4 projection = engine::math::orthographic(0.0f, 800.0f, 600.0f, 0.0f, -1.0f, 1.0f);

    // Clip space has y growing upward, so the top-left corner maps to (-1, 1)...
    CHECK(projection * Vec4{0.0f, 0.0f, 0.0f, 1.0f} == Vec4{-1.0f, 1.0f, 0.0f, 1.0f});
    // ...the bottom-right corner to (1, -1)...
    CHECK(projection * Vec4{800.0f, 600.0f, 0.0f, 1.0f} == Vec4{1.0f, -1.0f, 0.0f, 1.0f});
    // ...and the center to (0, 0).
    CHECK(projection * Vec4{400.0f, 300.0f, 0.0f, 1.0f} == Vec4{0.0f, 0.0f, 0.0f, 1.0f});
}

TEST_CASE("Mat4 functions run at compile time", "[math][mat4]") {
    // static_assert fails the build, not the test, if the math is wrong.
    constexpr Mat4 Move = engine::math::translation(Vec3{1.0f, 2.0f, 3.0f});
    static_assert(Move * Vec4{0.0f, 0.0f, 0.0f, 1.0f} == Vec4{1.0f, 2.0f, 3.0f, 1.0f});
    SUCCEED();
}
