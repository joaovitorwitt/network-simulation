#pragma once

// GlHandle: owns one OpenGL object and deletes it when destroyed. See carcosa ADR-0011.
//
// OpenGL names its objects (buffers, textures, shaders, ...) with numbers, and
// each kind has its own delete function (glDeleteBuffers, glDeleteTextures,
// ...). std::unique_ptr only manages pointers, so this small type does the same
// job for OpenGL numbers. 0 means "no object", as in OpenGL itself.
//
// Move-only, like unique_ptr: moving transfers ownership and leaves the source
// empty, and copying is not allowed (two owners would delete the object twice).
//
// The OpenGL context must still exist when a GlHandle is destroyed, so render
// objects must be declared after the Context (and are then destroyed first).

#include "engine/core/types.hpp"

namespace engine::render {

// Which kind of OpenGL object a handle owns; selects the delete function.
enum class GlObject : u8 {
    Buffer,
    VertexArray,
    Shader,
    Program,
    Texture,
};

// A class (private data) rather than a plain struct, because it has an
// invariant: only this type may delete the object, exactly once (carcosa ADR-0008 makes
// the same exception for Result).
class GlHandle {
  public:
    GlHandle() = default;
    // Takes ownership of an object just created by OpenGL. (The parameter names
    // differ from the members' so they do not shadow them.)
    GlHandle(GlObject object_kind, u32 gl_name) : kind(object_kind), object(gl_name) {}

    ~GlHandle();

    // The "rule of five": a type that deletes something in its destructor must
    // also decide what copying and moving do.
    GlHandle(const GlHandle&) = delete;
    GlHandle& operator=(const GlHandle&) = delete;
    GlHandle(GlHandle&& other) noexcept;
    GlHandle& operator=(GlHandle&& other) noexcept;

    // The OpenGL name, for passing to OpenGL functions. 0 if empty.
    [[nodiscard]] u32 id() const { return object; }

    // Deletes the object now (if any) and leaves the handle empty.
    void reset();

  private:
    GlObject kind = GlObject::Buffer;
    u32 object = 0;
};

} // namespace engine::render
