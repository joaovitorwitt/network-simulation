#include <engine/core/result.hpp>
#include <engine/platform/paths.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

TEST_CASE("executable_directory ends with a path separator", "[platform][paths]") {
    const std::string directory = engine::platform::executable_directory();

    REQUIRE_FALSE(directory.empty());
    CHECK((directory.back() == '/' || directory.back() == '\\'));
    // Every executable is built into build/<preset>/bin/ (CMAKE_RUNTIME_OUTPUT_DIRECTORY).
    CHECK(directory.find("bin") != std::string::npos);
}

TEST_CASE("asset_path points into the assets folder", "[platform][paths]") {
    const std::string path = engine::platform::asset_path("fonts/ui.ttf");

    CHECK(path == engine::platform::executable_directory() + "assets/fonts/ui.ttf");
}

TEST_CASE("user_data_directory creates a folder for the application", "[platform][paths]") {
    const engine::core::Result<std::string> directory =
        engine::platform::user_data_directory("netsim", "engine_tests");

    REQUIRE(directory.has_value());
    const std::string& path = directory.value();
    REQUIRE_FALSE(path.empty());
    CHECK((path.back() == '/' || path.back() == '\\'));
    CHECK(path.find("engine_tests") != std::string::npos);
    const std::filesystem::path folder{std::u8string{path.begin(), path.end()}};
    CHECK(std::filesystem::is_directory(folder));

    // Remove the folder the test created (not the shared "netsim" one).
    std::filesystem::remove_all(folder);
}
