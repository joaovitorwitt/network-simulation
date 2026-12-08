#pragma once

// Reading and writing files. See carcosa ADR-0012 (reading) and carcosa ADR-0014 (writing).
//
//     Result<std::vector<u8>> bytes = read_file(platform::asset_path("fonts/ui.ttf"));
//     if (!bytes) { log_error("{}", bytes.error().message); }
//
//     Result<void> saved = write_text_file(save_path, json_text);
//
// Paths are UTF-8 strings on every platform, so names such as "Joao/configuracao"
// with accents work on Windows too (where the C library's fopen would read them
// in an old 8-bit code page and fail).

#include <span>
#include <string_view>
#include <vector>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"

namespace engine::core {

// Reads a whole file into memory. Fails if the file does not exist or cannot be
// read; the error message contains the path.
[[nodiscard]] Result<std::vector<u8>> read_file(std::string_view utf8_path);

// Writes bytes to a file, replacing it if it exists. The folder must exist.
//
// Safe against crashes: the bytes go to "<path>.tmp" first, which is then
// renamed over the file. A rename happens completely or not at all, so if the
// program dies halfway through, the old file is still intact (a stray .tmp file
// may be left behind). Surviving a power cut would also need flushing to disk,
// which this does not do (carcosa ADR-0014).
[[nodiscard]] Result<void> write_file(std::string_view utf8_path, std::span<const u8> bytes);

// write_file for text (for example JSON). The text is written exactly as given:
// no newline conversion on Windows.
[[nodiscard]] Result<void> write_text_file(std::string_view utf8_path, std::string_view text);

} // namespace engine::core
