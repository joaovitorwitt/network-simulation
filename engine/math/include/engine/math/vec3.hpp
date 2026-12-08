#pragma once

#include "engine/core/types.hpp"

namespace engine::math {

// A 3D vector: a position, direction or displacement in space. Same rules as
// Vec2: a plain struct passed by value, operators as free functions.
struct Vec3 {
    f32 x;
    f32 y;
    f32 z;
};

[[nodiscard]] constexpr Vec3 operator+(Vec3 a, Vec3 b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

[[nodiscard]] constexpr Vec3 operator-(Vec3 a, Vec3 b) {
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

[[nodiscard]] constexpr Vec3 operator-(Vec3 v) {
    return Vec3{-v.x, -v.y, -v.z};
}

[[nodiscard]] constexpr Vec3 operator*(Vec3 v, f32 s) {
    return Vec3{v.x * s, v.y * s, v.z * s};
}

[[nodiscard]] constexpr Vec3 operator*(f32 s, Vec3 v) {
    return v * s;
}

[[nodiscard]] constexpr Vec3 operator/(Vec3 v, f32 s) {
    return Vec3{v.x / s, v.y / s, v.z / s};
}

[[nodiscard]] constexpr bool operator==(Vec3 a, Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

[[nodiscard]] constexpr f32 dot(Vec3 a, Vec3 b) {
    return (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
}

// Cross product: a vector perpendicular to both a and b, following the
// right-hand rule; its length is |a| * |b| * sin(angle between them).
[[nodiscard]] constexpr Vec3 cross(Vec3 a, Vec3 b) {
    return Vec3{
        (a.y * b.z) - (a.z * b.y),
        (a.z * b.x) - (a.x * b.z),
        (a.x * b.y) - (a.y * b.x),
    };
}

[[nodiscard]] f32 length(Vec3 v);

// v scaled to length 1. Returns {0, 0, 0} for a zero vector.
[[nodiscard]] Vec3 normalized(Vec3 v);

} // namespace engine::math
