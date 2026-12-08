#include "engine/render/shader.hpp"

#include <glad/gl.h>

#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "engine/core/assert.hpp"
#include "engine/core/result.hpp"
#include "engine/core/types.hpp"
#include "engine/math/mat4.hpp"
#include "engine/math/vec4.hpp"
#include "engine/render/context.hpp"
#include "engine/render/gl_handle.hpp"

namespace engine::render {

namespace {

// Reads a shader's or program's log (compiler errors and warnings). Shaders and
// programs have separate but identical-looking functions for this.
std::string shader_log(GLuint shader) {
    GLint length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    std::string log(static_cast<std::size_t>(length), '\0');
    glGetShaderInfoLog(shader, length, nullptr, log.data());
    return log;
}

std::string program_log(GLuint program) {
    GLint length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    std::string log(static_cast<std::size_t>(length), '\0');
    glGetProgramInfoLog(program, length, nullptr, log.data());
    return log;
}

core::Result<GlHandle> compile_stage(GLenum stage, std::string_view source,
                                     std::string_view stage_name) {
    const std::string full_source = prepare_shader_source(source);
    GlHandle shader{GlObject::Shader, glCreateShader(stage)};

    const char* text = full_source.c_str();
    glShaderSource(shader.id(), 1, &text, nullptr);
    glCompileShader(shader.id());

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader.id(), GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_FALSE) {
        // The log's line numbers count the #version line we added as line 1.
        return core::Error{
            std::format("{} shader failed to compile (line numbers include the "
                        "added #version line):\n{}",
                        stage_name, shader_log(shader.id())),
        };
    }
    return shader;
}

// glGetUniformLocation returns -1 for names the program does not use; OpenGL
// then ignores the glUniform* call, which is what we want.
GLint uniform_location(const Shader& shader, const char* name) {
    NETSIM_ASSERT(name != nullptr, "the uniform name cannot be null");
    return glGetUniformLocation(shader.program.id(), name);
}

} // namespace

std::string prepare_shader_source(std::string_view source) {
    NETSIM_ASSERT(source.find("#version") == std::string_view::npos,
                  "shader sources must not contain #version; it is added per platform");
    // Desktop OpenGL 3.3 core. The web build will use "#version 300 es" plus a
    // default float precision (carcosa ADR-0003).
    std::string result = "#version 330 core\n";
    result += source;
    return result;
}

core::Result<Shader> create_shader(Context& context, std::string_view vertex_source,
                                   std::string_view fragment_source) {
    NETSIM_ASSERT(context.handle != nullptr, "create_shader needs a live context");

    core::Result<GlHandle> vertex = compile_stage(GL_VERTEX_SHADER, vertex_source, "vertex");
    if (!vertex) {
        return vertex.error();
    }
    core::Result<GlHandle> fragment =
        compile_stage(GL_FRAGMENT_SHADER, fragment_source, "fragment");
    if (!fragment) {
        return fragment.error();
    }

    GlHandle program{GlObject::Program, glCreateProgram()};
    glAttachShader(program.id(), vertex.value().id());
    glAttachShader(program.id(), fragment.value().id());
    glLinkProgram(program.id());
    // The stages are no longer needed once linked; detaching lets OpenGL free
    // them when their GlHandles are destroyed at the end of this function.
    glDetachShader(program.id(), vertex.value().id());
    glDetachShader(program.id(), fragment.value().id());

    GLint linked = GL_FALSE;
    glGetProgramiv(program.id(), GL_LINK_STATUS, &linked);
    if (linked == GL_FALSE) {
        return core::Error{
            std::format("shader program failed to link:\n{}", program_log(program.id())),
        };
    }
    return Shader{.program = std::move(program)};
}

// OpenGL 3.3 sets uniforms on the program in use, so each setter selects the
// program first.

void set_uniform(Shader& shader, const char* name, const math::Mat4& value) {
    glUseProgram(shader.program.id());
    // GL_FALSE: do not transpose; our Mat4 is already column-major (carcosa ADR-0011).
    glUniformMatrix4fv(uniform_location(shader, name), 1, GL_FALSE, value.elements.data());
}

void set_uniform(Shader& shader, const char* name, math::Vec4 value) {
    glUseProgram(shader.program.id());
    glUniform4f(uniform_location(shader, name), value.x, value.y, value.z, value.w);
}

void set_uniform(Shader& shader, const char* name, i32 value) {
    glUseProgram(shader.program.id());
    glUniform1i(uniform_location(shader, name), value);
}

} // namespace engine::render
