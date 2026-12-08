#pragma once

// Short names for fixed-width numeric types, used everywhere in the engine.
//
// The C++ standard only guarantees minimum sizes for int, long, etc.; their
// real size depends on the platform. The std::intN_t types have exact sizes.
//
// These aliases live directly in namespace engine (not engine::core) so every
// module can use them unqualified, e.g. "f32" inside engine::math.

#include <cstdint>

namespace engine {

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using f32 = float;
using f64 = double;

// float and double are not guaranteed to be 32 and 64 bits by the standard,
// but they are on every platform we target. Fail the build if that ever changes.
static_assert(sizeof(f32) == 4, "f32 must be 32 bits");
static_assert(sizeof(f64) == 8, "f64 must be 64 bits");

} // namespace engine
