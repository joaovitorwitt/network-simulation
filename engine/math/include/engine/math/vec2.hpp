#pragma once

#include "engine/core/types.hpp"

namespace engine::math {

// A 2D vector: a position, a direction or a displacement in the plane.
// A plain struct with public fields, passed by value (it is only 8 bytes).
struct Vec2 {
    f32 x;
    f32 y;
};

// Operator overloading lets math read like math: a + b * 2.0f.
// constexpr: can also run at compile time. inline is implied by constexpr,
// so defining these in a header does not cause duplicate-symbol link errors.

[[nodiscard]] constexpr Vec2 operator+(Vec2 a, Vec2 b) {
    return Vec2{a.x + b.x, a.y + b.y};
}

[[nodiscard]] constexpr Vec2 operator-(Vec2 a, Vec2 b) {
    return Vec2{a.x - b.x, a.y - b.y};
}

// Unary minus: -v points the opposite way.
[[nodiscard]] constexpr Vec2 operator-(Vec2 v) {
    return Vec2{-v.x, -v.y};
}

[[nodiscard]] constexpr Vec2 operator*(Vec2 v, f32 s) {
    return Vec2{v.x * s, v.y * s};
}

[[nodiscard]] constexpr Vec2 operator*(f32 s, Vec2 v) {
    return v * s;
}

[[nodiscard]] constexpr Vec2 operator/(Vec2 v, f32 s) {
    return Vec2{v.x / s, v.y / s};
}

// Exact comparison. Floating-point results often differ in the last bits, so
// prefer comparing with a tolerance for computed values.
[[nodiscard]] constexpr bool operator==(Vec2 a, Vec2 b) {
    return a.x == b.x && a.y == b.y;
}

// Dot product: |a| * |b| * cos(angle between them).
// Zero when the vectors are perpendicular.
[[nodiscard]] constexpr f32 dot(Vec2 a, Vec2 b) {
    return (a.x * b.x) + (a.y * b.y);
}

// Length (magnitude) of v.
[[nodiscard]] f32 length(Vec2 v);

// v scaled to length 1, pointing the same way. Returns {0, 0} for a zero vector
// instead of dividing by zero.
[[nodiscard]] Vec2 normalized(Vec2 v);

} // namespace engine::math
