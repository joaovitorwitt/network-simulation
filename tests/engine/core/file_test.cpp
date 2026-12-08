#include <engine/core/file.hpp>
#include <engine/core/result.hpp>
#include <engine/core/types.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <string_view>
#include <vector>

using engine::u8;

namespace {

// Writes `bytes` to a new file in the system's temporary folder and returns its
// UTF-8 path. The test (not the engine) may use std::ofstream and exceptions.
std::string write_temp_file(std::u8string_view name, const std::vector<u8>& bytes) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
    std::ofstream file{path, std::ios::binary};
    // ostream::write takes const char*; same bytes, seen as char.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.close();
    const std::u8string utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

} // namespace

TEST_CASE("read_file returns the file's bytes exactly", "[core][file]") {
    // Includes 0x0D 0x0A (CR LF) and 0x00: binary mode must keep them as they are.
    const std::vector<u8> content = {0x00, 0x41, 0x0D, 0x0A, 0xFF};
    const std::string path = write_temp_file(u8"engine_read_file_test.bin", content);

    const engine::core::Result<std::vector<u8>> bytes = engine::core::read_file(path);

    REQUIRE(bytes.has_value());
    CHECK(bytes.value() == content);
    std::filesystem::remove(std::filesystem::path{std::u8string{path.begin(), path.end()}});
}

TEST_CASE("read_file handles names with non-ASCII characters", "[core][file]") {
    const std::vector<u8> content = {1, 2, 3};
    const std::string path = write_temp_file(u8"engine_configuração_ü.bin", content);

    const engine::core::Result<std::vector<u8>> bytes = engine::core::read_file(path);

    REQUIRE(bytes.has_value());
    CHECK(bytes.value() == content);
    std::filesystem::remove(std::filesystem::path{std::u8string{path.begin(), path.end()}});
}

TEST_CASE("read_file reports a missing file", "[core][file]") {
    const engine::core::Result<std::vector<u8>> bytes =
        engine::core::read_file("this/file/does/not/exist.bin");

    REQUIRE_FALSE(bytes.has_value());
    CHECK(std::string_view{bytes.error().message}.starts_with("could not open"));
}

namespace {

// A UTF-8 path in the system's temporary folder (the file is not created).
std::string temp_path(std::u8string_view name) {
    const std::u8string utf8 = (std::filesystem::temp_directory_path() / name).u8string();
    return {utf8.begin(), utf8.end()};
}

std::filesystem::path fs_path(const std::string& utf8) {
    return std::filesystem::path{std::u8string{utf8.begin(), utf8.end()}};
}

} // namespace

TEST_CASE("write_file creates a file that read_file reads back", "[core][file]") {
    const std::string path = temp_path(u8"engine_write_file_test_ç.bin");
    const std::vector<u8> content = {0x00, 0x0A, 0x0D, 0xFF};

    REQUIRE(engine::core::write_file(path, content).has_value());

    const engine::core::Result<std::vector<u8>> bytes = engine::core::read_file(path);
    REQUIRE(bytes.has_value());
    CHECK(bytes.value() == content);
    // The temporary file was renamed, not left behind.
    CHECK(std::filesystem::exists(fs_path(path + ".tmp")) == false);
    std::filesystem::remove(fs_path(path));
}

TEST_CASE("write_file replaces an existing file", "[core][file]") {
    const std::string path = temp_path(u8"engine_write_file_replace_test.bin");
    REQUIRE(engine::core::write_file(path, std::vector<u8>{1, 2, 3, 4, 5}).has_value());

    REQUIRE(engine::core::write_file(path, std::vector<u8>{9}).has_value());

    const engine::core::Result<std::vector<u8>> bytes = engine::core::read_file(path);
    REQUIRE(bytes.has_value());
    CHECK(bytes.value() == std::vector<u8>{9});
    std::filesystem::remove(fs_path(path));
}

TEST_CASE("write_text_file writes text without newline conversion", "[core][file]") {
    const std::string path = temp_path(u8"engine_write_text_file_test.txt");

    REQUIRE(engine::core::write_text_file(path, "a\nb").has_value());

    const engine::core::Result<std::vector<u8>> bytes = engine::core::read_file(path);
    REQUIRE(bytes.has_value());
    CHECK(bytes.value() == std::vector<u8>{'a', '\n', 'b'});
    std::filesystem::remove(fs_path(path));
}

TEST_CASE("write_file reports a folder that does not exist", "[core][file]") {
    const engine::core::Result<void> written =
        engine::core::write_file("this/folder/does/not/exist.bin", std::vector<u8>{1});

    REQUIRE_FALSE(written.has_value());
    CHECK(std::string_view{written.error().message}.starts_with("could not create"));
}
