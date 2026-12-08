#include <engine/core/result.hpp>
#include <engine/platform/platform.hpp>
#include <engine/platform/window.hpp>
#include <engine/render/context.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string_view>

using engine::core::Result;

// CI machines have no GPU, so successful OpenGL rendering is verified by
// running the samples (carcosa ADR-0011). What can be tested anywhere is that failures
// come back as errors instead of crashing.

TEST_CASE("create_context fails cleanly on a window without OpenGL", "[render][context]") {
    const Result<engine::platform::Platform> platform =
        engine::platform::init_platform({.headless = true});
    REQUIRE(platform.has_value());
    Result<engine::platform::Window> window =
        engine::platform::create_window(platform.value(), {.opengl = false});
    REQUIRE(window.has_value());

    const Result<engine::render::Context> context =
        engine::render::create_context(window.value(), {});

    REQUIRE_FALSE(context.has_value());
    CHECK(std::string_view{context.error().message}.starts_with(
        "could not create the OpenGL context"));
}
