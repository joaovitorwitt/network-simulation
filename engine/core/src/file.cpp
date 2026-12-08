#include "engine/core/file.hpp"

#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"

namespace engine::core {

namespace {

// std::filesystem::path treats a char8_t string as UTF-8 on every platform
// (and converts it to UTF-16 on Windows). A plain char string would be read in
// the system's 8-bit code page on Windows instead.
std::filesystem::path path_from_utf8(std::string_view utf8) {
    std::u8string text;
    text.reserve(utf8.size());
    for (const char c : utf8) {
        text.push_back(static_cast<char8_t>(c));
    }
    return std::filesystem::path{text};
}

} // namespace

Result<std::vector<u8>> read_file(std::string_view utf8_path) {
    // Binary mode: bytes are read exactly as stored (no newline conversion on
    // Windows). Streams do not throw unless asked to, so no exceptions here.
    std::ifstream file{path_from_utf8(utf8_path), std::ios::binary};
    if (!file) {
        return Error{std::format("could not open '{}'", utf8_path)};
    }

    // Find the size by moving to the end, then go back to the start.
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    file.seekg(0, std::ios::beg);
    if (size < 0) {
        return Error{std::format("could not get the size of '{}'", utf8_path)};
    }

    std::vector<u8> bytes(static_cast<std::size_t>(size));
    // istream::read takes char*; u8 and char have the same size and layout.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    if (!file) {
        return Error{std::format("could not read '{}'", utf8_path)};
    }
    return bytes;
}

Result<void> write_file(std::string_view utf8_path, std::span<const u8> bytes) {
    const std::filesystem::path target = path_from_utf8(utf8_path);
    std::filesystem::path temporary = target;
    temporary += ".tmp";

    {
        // An ofstream empties an existing file when opening it, so an old .tmp
        // file left by an earlier crash is overwritten.
        std::ofstream file{temporary, std::ios::binary};
        if (!file) {
            return Error{std::format("could not create '{}.tmp'", utf8_path)};
        }
        // ostream::write takes const char*; same bytes, seen as char.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        // close() writes out what the stream still holds in memory; a full disk
        // shows up here, so check the stream after it.
        file.close();
        if (!file) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return Error{std::format("could not write '{}.tmp'", utf8_path)};
        }
    }

    // The std::error_code overloads of std::filesystem report failures through
    // the code instead of throwing. rename replaces an existing target.
    std::error_code error;
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return Error{std::format("could not replace '{}': {}", utf8_path, error.message())};
    }
    return ok();
}

Result<void> write_text_file(std::string_view utf8_path, std::string_view text) {
    // The same bytes, seen as u8 instead of char (same size and layout).
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const std::span<const u8> bytes{reinterpret_cast<const u8*>(text.data()), text.size()};
    return write_file(utf8_path, bytes);
}

} // namespace engine::core
