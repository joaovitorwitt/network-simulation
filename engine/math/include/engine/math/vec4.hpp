#pragma once

#include "engine/core/types.hpp"

namespace engine::math {

// A 4D vector. Two common uses:
// - Homogeneous coordinates for 3D math with a Mat4: a point is {x, y, z, 1}
//   (translations move it), a direction is {x, y, z, 0} (translations do not).
// - Colors: {red, green, blue, alpha}, each from 0 to 1.
struct Vec4 {
    f32 x;
    f32 y;
    f32 z;
    f32 w;
};

[[nodiscard]] constexpr Vec4 operator+(Vec4 a, Vec4 b) {
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

[[nodiscard]] constexpr Vec4 operator-(Vec4 a, Vec4 b) {
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

[[nodiscard]] constexpr Vec4 operator*(Vec4 v, f32 s) {
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

[[nodiscard]] constexpr Vec4 operator*(f32 s, Vec4 v) {
    return v * s;
}

[[nodiscard]] constexpr bool operator==(Vec4 a, Vec4 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

[[nodiscard]] constexpr f32 dot(Vec4 a, Vec4 b) {
    return (a.x * b.x) + (a.y * b.y) + (a.z * b.z) + (a.w * b.w);
}

} // namespace engine::math
