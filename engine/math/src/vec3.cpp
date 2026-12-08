#include "engine/math/vec3.hpp"

#include <cmath>

#include "engine/core/types.hpp"

namespace engine::math {

f32 length(Vec3 v) {
    return std::sqrt(dot(v, v));
}

Vec3 normalized(Vec3 v) {
    const f32 len = length(v);
    if (len == 0.0f) {
        return Vec3{0.0f, 0.0f, 0.0f};
    }
    return v / len;
}

} // namespace engine::math
