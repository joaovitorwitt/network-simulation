#include <engine/core/types.hpp>
#include <engine/core/utf8.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string_view>
#include <vector>

using engine::u32;
using engine::core::ReplacementCharacter;

namespace {

std::vector<u32> decode_all(std::string_view text) {
    std::vector<u32> code_points;
    std::size_t index = 0;
    while (index < text.size()) {
        code_points.push_back(engine::core::decode_utf8(text, index));
    }
    return code_points;
}

} // namespace

TEST_CASE("decode_utf8 reads ASCII as one byte per character", "[core][utf8]") {
    CHECK(decode_all("Hi!") == std::vector<u32>{'H', 'i', '!'});
}

TEST_CASE("decode_utf8 reads multi-byte characters", "[core][utf8]") {
    // "ação" is a, ç (C3 A7), ã (C3 A3), o: 6 bytes, 4 characters.
    CHECK(decode_all("a\xC3\xA7\xC3\xA3o") == std::vector<u32>{'a', 0xE7, 0xE3, 'o'});
    // Euro sign: 3 bytes. An emoji (U+1F600): 4 bytes.
    CHECK(decode_all("\xE2\x82\xAC") == std::vector<u32>{0x20AC});
    CHECK(decode_all("\xF0\x9F\x98\x80") == std::vector<u32>{0x1F600});
}

TEST_CASE("decode_utf8 replaces invalid bytes and keeps going", "[core][utf8]") {
    // A lone continuation byte, then valid text.
    CHECK(decode_all("\x80"
                     "A") == std::vector<u32>{ReplacementCharacter, 'A'});
    // A 2-byte sequence cut short at the end of the text.
    CHECK(decode_all("A\xC3") == std::vector<u32>{'A', ReplacementCharacter});
    // An "overlong" encoding of '/' (C0 AF), which must be rejected; each of its
    // two bytes becomes a replacement character.
    CHECK(decode_all("\xC0\xAF") == std::vector<u32>{ReplacementCharacter, ReplacementCharacter});
}
