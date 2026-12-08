#include <engine/render/gl_handle.hpp>
#include <engine/render/shader.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>

// Compiling shaders needs a GPU, so it is verified by running hello_triangle
// (carcosa ADR-0011). These tests cover what runs on the CPU.

TEST_CASE("prepare_shader_source adds the desktop version line", "[render][shader]") {
    const std::string source = engine::render::prepare_shader_source("void main() {}\n");

    CHECK(source == "#version 330 core\nvoid main() {}\n");
}

TEST_CASE("an empty GlHandle owns nothing and moves safely", "[render][gl_handle]") {
    // Only empty handles here: destroying a handle that owns an object calls
    // OpenGL, which needs a context.
    engine::render::GlHandle first;
    CHECK(first.id() == 0);

    const engine::render::GlHandle second = std::move(first);
    CHECK(second.id() == 0);
}
