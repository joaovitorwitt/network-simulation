#include <engine/core/types.hpp>
#include <engine/math/vec3.hpp>
#include <engine/math/vec4.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using engine::f32;
using engine::math::Vec3;
using engine::math::Vec4;

namespace {

bool nearly_equal(f32 a, f32 b, f32 epsilon = 1e-6f) {
    return std::fabs(a - b) <= epsilon;
}

} // namespace

TEST_CASE("Vec3 arithmetic operators", "[math][vec3]") {
    const Vec3 a{1.0f, 2.0f, 3.0f};
    const Vec3 b{4.0f, 6.0f, 8.0f};

    CHECK(a + b == Vec3{5.0f, 8.0f, 11.0f});
    CHECK(b - a == Vec3{3.0f, 4.0f, 5.0f});
    CHECK(-a == Vec3{-1.0f, -2.0f, -3.0f});
    CHECK(a * 2.0f == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(2.0f * a == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(b / 2.0f == Vec3{2.0f, 3.0f, 4.0f});
}

TEST_CASE("Vec3 dot and cross products", "[math][vec3]") {
    const Vec3 x{1.0f, 0.0f, 0.0f};
    const Vec3 y{0.0f, 1.0f, 0.0f};
    const Vec3 z{0.0f, 0.0f, 1.0f};

    CHECK(engine::math::dot(Vec3{1.0f, 2.0f, 3.0f}, Vec3{4.0f, 5.0f, 6.0f}) == 32.0f);
    CHECK(engine::math::dot(x, y) == 0.0f);
    // Right-hand rule: x cross y is z, and swapping the order flips the sign.
    CHECK(engine::math::cross(x, y) == z);
    CHECK(engine::math::cross(y, x) == -z);
}

TEST_CASE("Vec3 length and normalized", "[math][vec3]") {
    CHECK(engine::math::length(Vec3{2.0f, 3.0f, 6.0f}) == 7.0f);

    const Vec3 n = engine::math::normalized(Vec3{0.0f, 3.0f, 4.0f});
    CHECK(nearly_equal(n.y, 0.6f));
    CHECK(nearly_equal(n.z, 0.8f));
    CHECK(engine::math::normalized(Vec3{0.0f, 0.0f, 0.0f}) == Vec3{0.0f, 0.0f, 0.0f});
}

TEST_CASE("Vec4 arithmetic and dot product", "[math][vec4]") {
    const Vec4 a{1.0f, 2.0f, 3.0f, 4.0f};
    const Vec4 b{1.0f, 1.0f, 1.0f, 1.0f};

    CHECK(a + b == Vec4{2.0f, 3.0f, 4.0f, 5.0f});
    CHECK(a - b == Vec4{0.0f, 1.0f, 2.0f, 3.0f});
    CHECK(a * 2.0f == Vec4{2.0f, 4.0f, 6.0f, 8.0f});
    CHECK(engine::math::dot(a, b) == 10.0f);
}
