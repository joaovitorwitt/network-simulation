#include <engine/core/result.hpp>
#include <engine/platform/platform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <utility>

using engine::platform::Platform;

// Platform tests run headless (SDL's in-memory "dummy" video driver), so they
// need no screen and work on CI machines.

namespace {

constexpr engine::platform::PlatformDesc Headless{.headless = true};

} // namespace

TEST_CASE("init_platform succeeds headless", "[platform]") {
    engine::core::Result<Platform> platform = engine::platform::init_platform(Headless);

    REQUIRE(platform.has_value());
    CHECK(platform.value().state != nullptr);
}

TEST_CASE("the platform can be initialized again after it is destroyed", "[platform]") {
    {
        const engine::core::Result<Platform> first = engine::platform::init_platform(Headless);
        REQUIRE(first.has_value());
    } // first is destroyed here, which shuts SDL down

    const engine::core::Result<Platform> second = engine::platform::init_platform(Headless);
    REQUIRE(second.has_value());
}

TEST_CASE("moving a Platform transfers ownership", "[platform]") {
    engine::core::Result<Platform> platform = engine::platform::init_platform(Headless);
    REQUIRE(platform.has_value());

    const Platform moved = std::move(platform.value());

    CHECK(moved.state != nullptr);
    // The moved-from Platform owns nothing, so destroying it does not shut
    // SDL down a second time.
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    CHECK(platform.value().state == nullptr);
}
