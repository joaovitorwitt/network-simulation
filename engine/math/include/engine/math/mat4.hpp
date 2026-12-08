#pragma once

// 4x4 matrices: transformations (move, scale, rotate) and projections, used
// with Vec4 in homogeneous coordinates. See carcosa ADR-0011.
//
// Storage is COLUMN-MAJOR, like OpenGL: the 16 numbers are stored column by
// column, so element (column c, row r) is elements[c * 4 + r]. A Mat4 can be
// passed to a shader as-is (glUniformMatrix4fv with transpose = GL_FALSE).
// Math books write matrices row by row, so the storage order reads transposed
// compared to a book; use at(m, column, row) and you never deal with indices.
//
// Multiplication order: (a * b) * v applies b first, then a. So
// translation(t) * scale(s) scales first, then moves.

#include <array>
#include <cstddef>

#include "engine/core/types.hpp"
#include "engine/math/vec3.hpp"
#include "engine/math/vec4.hpp"

namespace engine::math {

struct Mat4 {
    std::array<f32, 16> elements;
};

static_assert(sizeof(Mat4) == 16 * sizeof(f32), "Mat4 must be exactly 16 tightly packed floats");

// Element in the given column and row (both 0 to 3).
[[nodiscard]] constexpr f32 at(const Mat4& m, std::size_t column, std::size_t row) {
    return m.elements[(column * 4) + row];
}

constexpr void set(Mat4& m, std::size_t column, std::size_t row, f32 value) {
    m.elements[(column * 4) + row] = value;
}

// The matrix that changes nothing: 1 on the diagonal, 0 elsewhere.
[[nodiscard]] constexpr Mat4 identity() {
    Mat4 m{};
    for (std::size_t i = 0; i < 4; ++i) {
        set(m, i, i, 1.0f);
    }
    return m;
}

// Matrix product: element (c, r) is the dot product of row r of a and column c
// of b.
[[nodiscard]] constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            f32 sum = 0.0f;
            for (std::size_t k = 0; k < 4; ++k) {
                sum += at(a, k, row) * at(b, column, k);
            }
            set(result, column, row, sum);
        }
    }
    return result;
}

// Transforms v: the result is x * column0 + y * column1 + z * column2 + w * column3.
[[nodiscard]] constexpr Vec4 operator*(const Mat4& m, Vec4 v) {
    const auto row = [&](std::size_t r) {
        return (at(m, 0, r) * v.x) + (at(m, 1, r) * v.y) + (at(m, 2, r) * v.z) +
               (at(m, 3, r) * v.w);
    };
    return Vec4{row(0), row(1), row(2), row(3)};
}

[[nodiscard]] constexpr bool operator==(const Mat4& a, const Mat4& b) {
    return a.elements == b.elements;
}

// Moves points by t. The offset lives in the last column, which only affects
// vectors with w = 1 (points), not w = 0 (directions).
[[nodiscard]] constexpr Mat4 translation(Vec3 t) {
    Mat4 m = identity();
    set(m, 3, 0, t.x);
    set(m, 3, 1, t.y);
    set(m, 3, 2, t.z);
    return m;
}

// Scales each axis by the matching component of s.
[[nodiscard]] constexpr Mat4 scale(Vec3 s) {
    Mat4 m = identity();
    set(m, 0, 0, s.x);
    set(m, 1, 1, s.y);
    set(m, 2, 2, s.z);
    return m;
}

// Orthographic projection: maps the box [left, right] x [bottom, top] x
// [near_plane, far_plane] to OpenGL's clip space, the cube from -1 to 1 on every axis, with
// no perspective (distant things are not smaller). Used for 2D.
//
// Passing bottom > top flips y: orthographic(0, width, height, 0, -1, 1) puts
// the origin at the top-left with y growing downward, as on screen (carcosa ADR-0011).
//
// (The depth limits are not called near/far: <windows.h> defines those words
// as macros, which would break any file that includes it first.)
[[nodiscard]] constexpr Mat4 orthographic(f32 left, f32 right, f32 bottom, f32 top, f32 near_plane,
                                          f32 far_plane) {
    Mat4 m{};
    set(m, 0, 0, 2.0f / (right - left));
    set(m, 1, 1, 2.0f / (top - bottom));
    set(m, 2, 2, -2.0f / (far_plane - near_plane));
    set(m, 3, 0, -(right + left) / (right - left));
    set(m, 3, 1, -(top + bottom) / (top - bottom));
    set(m, 3, 2, -(far_plane + near_plane) / (far_plane - near_plane));
    set(m, 3, 3, 1.0f);
    return m;
}

} // namespace engine::math
