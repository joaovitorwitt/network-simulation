#pragma once

// UTF-8 decoding: from bytes to Unicode code points. See carcosa ADR-0012.
//
// UTF-8 stores each character (code point) in 1 to 4 bytes:
//   U+0000-U+007F    0xxxxxxx                              (ASCII, 1 byte)
//   U+0080-U+07FF    110xxxxx 10xxxxxx                     ("ç" = C3 A7)
//   U+0800-U+FFFF    1110xxxx 10xxxxxx 10xxxxxx            ("€" = E2 82 AC)
//   U+10000-U+10FFFF 11110xxx 10xxxxxx 10xxxxxx 10xxxxxx   (emoji)
// The x bits, concatenated, are the code point.
//
//     std::size_t i = 0;
//     while (i < text.size()) {
//         const u32 code_point = decode_utf8(text, i); // advances i
//     }

#include <cstddef>
#include <string_view>

#include "engine/core/types.hpp"

namespace engine::core {

// U+FFFD, the standard "replacement character" for invalid input.
inline constexpr u32 ReplacementCharacter = 0xFFFD;

// Decodes the code point starting at text[index] and moves index past it.
// Invalid or truncated sequences return ReplacementCharacter and skip one byte,
// so decoding always makes progress. index must be < text.size().
[[nodiscard]] u32 decode_utf8(std::string_view text, std::size_t& index);

} // namespace engine::core
