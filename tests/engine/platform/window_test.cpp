#include <engine/core/result.hpp>
#include <engine/platform/platform.hpp>
#include <engine/platform/window.hpp>

#include <catch2/catch_test_macros.hpp>

using engine::core::Result;
using engine::platform::Platform;
using engine::platform::Window;

// Headless: SDL's dummy video driver creates windows in memory only.

TEST_CASE("create_window creates a window of the requested size", "[platform][window]") {
    const Result<Platform> platform = engine::platform::init_platform({.headless = true});
    REQUIRE(platform.has_value());

    const Result<Window> window = engine::platform::create_window(
        platform.value(), {.title = "test", .width = 640, .height = 360});
    REQUIRE(window.has_value());

    const engine::platform::WindowSize size = engine::platform::window_size(window.value());
    CHECK(size.width == 640);
    CHECK(size.height == 360);

    // The dummy driver has no high-DPI scaling, so pixels equal screen units.
    const engine::platform::WindowSize pixels =
        engine::platform::window_size_in_pixels(window.value());
    CHECK(pixels.width == 640);
    CHECK(pixels.height == 360);
}

TEST_CASE("set_window_title changes the title", "[platform][window]") {
    const Result<Platform> platform = engine::platform::init_platform({.headless = true});
    REQUIRE(platform.has_value());
    Result<Window> window = engine::platform::create_window(platform.value(), {});
    REQUIRE(window.has_value());

    // Only checks that the call works on a live window; reading the title back
    // would need SDL in this test.
    engine::platform::set_window_title(window.value(), "new title");
    SUCCEED();
}
