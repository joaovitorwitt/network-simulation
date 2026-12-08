#include "engine/math/vec2.hpp"

#include <cmath>

#include "engine/core/types.hpp"

namespace engine::math {

f32 length(Vec2 v) {
    return std::sqrt(dot(v, v));
}

Vec2 normalized(Vec2 v) {
    const f32 len = length(v);
    if (len == 0.0f) {
        return Vec2{0.0f, 0.0f};
    }
    return v / len;
}

} // namespace engine::math
