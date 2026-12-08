#include "engine/render/gl_handle.hpp"

#include <glad/gl.h>

#include <utility>

namespace engine::render {

GlHandle::~GlHandle() {
    reset();
}

// noexcept: moving never fails. Containers such as std::vector only move their
// elements (instead of copying) when the move is noexcept.
GlHandle::GlHandle(GlHandle&& other) noexcept
    // std::exchange sets other.object_ to 0 and returns its old value, so the
    // source no longer owns the object.
    : kind_(other.kind_), object_(std::exchange(other.object_, 0U)) {}

GlHandle& GlHandle::operator=(GlHandle&& other) noexcept {
    // `a = std::move(a)` must not delete a's own object.
    if (this != &other) {
        reset();
        kind_ = other.kind_;
        object_ = std::exchange(other.object_, 0U);
    }
    return *this;
}

void GlHandle::reset() {
    if (object_ == 0) {
        return;
    }
    switch (kind_) {
        case GlObject::Buffer:
            glDeleteBuffers(1, &object_);
            break;
        case GlObject::VertexArray:
            glDeleteVertexArrays(1, &object_);
            break;
        case GlObject::Shader:
            glDeleteShader(object_);
            break;
        case GlObject::Program:
            glDeleteProgram(object_);
            break;
        case GlObject::Texture:
            glDeleteTextures(1, &object_);
            break;
    }
    object_ = 0;
}

} // namespace engine::render
