#include <engine/core/types.hpp>
#include <engine/math/vec2.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using engine::f32;
using engine::math::Vec2;

namespace {

// True when a and b differ by at most epsilon. Computed floating-point values
// are rarely exactly equal, so most comparisons need a tolerance.
bool nearly_equal(f32 a, f32 b, f32 epsilon = 1e-6f) {
    return std::fabs(a - b) <= epsilon;
}

} // namespace

TEST_CASE("Vec2 arithmetic operators", "[math][vec2]") {
    const Vec2 a{1.0f, 2.0f};
    const Vec2 b{3.0f, 5.0f};

    // These values are exact in floating point, so == is safe here.
    CHECK(a + b == Vec2{4.0f, 7.0f});
    CHECK(b - a == Vec2{2.0f, 3.0f});
    CHECK(-a == Vec2{-1.0f, -2.0f});
    CHECK(a * 2.0f == Vec2{2.0f, 4.0f});
    CHECK(2.0f * a == Vec2{2.0f, 4.0f});
    CHECK(b / 2.0f == Vec2{1.5f, 2.5f});
}

TEST_CASE("Vec2 dot product", "[math][vec2]") {
    CHECK(engine::math::dot(Vec2{1.0f, 2.0f}, Vec2{3.0f, 4.0f}) == 11.0f);

    // Perpendicular vectors have a dot product of zero.
    CHECK(engine::math::dot(Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}) == 0.0f);
}

TEST_CASE("Vec2 length", "[math][vec2]") {
    // The 3-4-5 right triangle: sqrt(3*3 + 4*4) is exactly 5.
    CHECK(engine::math::length(Vec2{3.0f, 4.0f}) == 5.0f);
    CHECK(engine::math::length(Vec2{0.0f, 0.0f}) == 0.0f);
}

TEST_CASE("Vec2 normalized", "[math][vec2]") {
    SECTION("result has length 1 and keeps the direction") {
        const Vec2 n = engine::math::normalized(Vec2{3.0f, 4.0f});
        CHECK(nearly_equal(engine::math::length(n), 1.0f));
        CHECK(nearly_equal(n.x, 0.6f));
        CHECK(nearly_equal(n.y, 0.8f));
    }

    SECTION("zero vector stays zero instead of dividing by zero") {
        CHECK(engine::math::normalized(Vec2{0.0f, 0.0f}) == Vec2{0.0f, 0.0f});
    }
}
