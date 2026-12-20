#pragma once

// Drawing shared by the two byte views (the inspector's and the comparison's):
// the background behind marked bytes, in the columns of frame_inspector.hpp.

#include <imgui.h>

#include <cstddef>

namespace netsim::designer {

// The widest line of the byte view, in characters: ascii_column(15) + 1.
inline constexpr float ByteViewCharacters = 74.0f;

// The width of one character of the current font, if it is monospace.
[[nodiscard]] float character_width();

// Marks one byte of a line in both halves. When the next byte is marked too,
// the space between them is filled, so a field reads as one block.
void mark_byte(ImDrawList& draw_list, ImVec2 line_start, float char_width, float line_height,
               std::size_t column, bool next_marked, ImU32 color);

} // namespace netsim::designer
