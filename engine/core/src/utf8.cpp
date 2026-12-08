#include "engine/core/utf8.hpp"

#include <cstddef>
#include <string_view>

#include "engine/core/assert.hpp"
#include "engine/core/types.hpp"

namespace engine::core {

u32 decode_utf8(std::string_view text, std::size_t& index) {
    NETSIM_ASSERT(index < text.size(), "decode_utf8 needs a byte to decode");
    // char may be signed; work with the byte's unsigned value.
    const auto byte = [&](std::size_t i) { return static_cast<u32>(static_cast<u8>(text[i])); };

    const u32 first = byte(index);
    u32 code_point = 0;
    std::size_t length = 0;
    u32 minimum = 0; // smallest code point that needs this many bytes
    if (first < 0x80) {
        index += 1;
        return first;
    }
    if ((first & 0xE0U) == 0xC0U) {
        length = 2;
        code_point = first & 0x1FU;
        minimum = 0x80;
    } else if ((first & 0xF0U) == 0xE0U) {
        length = 3;
        code_point = first & 0x0FU;
        minimum = 0x800;
    } else if ((first & 0xF8U) == 0xF0U) {
        length = 4;
        code_point = first & 0x07U;
        minimum = 0x10000;
    } else {
        // A continuation byte (10xxxxxx) or an invalid byte where a character
        // should start.
        index += 1;
        return ReplacementCharacter;
    }

    if (index + length > text.size()) {
        index += 1; // truncated at the end of the text
        return ReplacementCharacter;
    }
    for (std::size_t i = 1; i < length; ++i) {
        const u32 next = byte(index + i);
        if ((next & 0xC0U) != 0x80U) {
            index += 1; // not a continuation byte
            return ReplacementCharacter;
        }
        code_point = (code_point << 6U) | (next & 0x3FU);
    }

    // Reject "overlong" encodings (a character written with more bytes than
    // needed), UTF-16 surrogates and values beyond Unicode's range.
    if (code_point < minimum || (code_point >= 0xD800 && code_point <= 0xDFFF) ||
        code_point > 0x10FFFF) {
        index += 1;
        return ReplacementCharacter;
    }
    index += length;
    return code_point;
}

} // namespace engine::core
