#pragma once

// Shaders: small programs that run on the GPU. A shader program has two stages:
// the vertex shader places each vertex on screen, and the fragment shader picks
// the color of each pixel inside the resulting triangles. See carcosa ADR-0011.
//
//     Result<Shader> shader = create_shader(context, VertexSource, FragmentSource);
//     if (!shader) { log_error("{}", shader.error().message); }  // compile errors
//     set_uniform(shader.value(), "u_projection", projection);
//
// Sources are written WITHOUT a #version line, in the subset of GLSL shared by
// desktop OpenGL 3.3 and OpenGL ES 3.0 / WebGL2 (carcosa ADR-0003); prepare_shader_source
// adds the right version line for the platform.

#include <string>
#include <string_view>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/math/mat4.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/context.hpp"
#include "engine/render/gl_handle.hpp"

namespace engine::render {

// A compiled and linked shader program. Move-only.
struct Shader {
    GlHandle program;
};

// The source as given to the driver: the platform's #version line, then the
// source. Desktop: "#version 330 core".
[[nodiscard]] std::string prepare_shader_source(std::string_view source);

// Compiles both stages and links them. On failure the error message contains
// the driver's compile or link log, which names the line with the problem.
[[nodiscard]] core::Result<Shader> create_shader(Context& context, std::string_view vertex_source,
                                                 std::string_view fragment_source);

// Uniforms are values the program reads but that stay the same for a whole draw
// call (a projection matrix, a color, which texture unit to sample). A name the
// shader does not use is ignored (the driver removes unused uniforms).
void set_uniform(Shader& shader, const char* name, const math::Mat4& value);
void set_uniform(Shader& shader, const char* name, math::Vec4 value);
void set_uniform(Shader& shader, const char* name, i32 value);

} // namespace engine::render
