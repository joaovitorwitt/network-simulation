#include "byte_marks.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>

#include "frame_inspector.hpp"

namespace netsim::designer {

namespace {

// Fills the background of `count` characters starting at `character`.
void fill_characters(ImDrawList& draw_list, ImVec2 line_start, float char_width, float line_height,
                     std::size_t character, std::size_t count, ImU32 color) {
    const ImVec2 top_left{line_start.x + (static_cast<float>(character) * char_width),
                          line_start.y};
    const ImVec2 bottom_right{top_left.x + (static_cast<float>(count) * char_width),
                              line_start.y + line_height};
    draw_list.AddRectFilled(top_left, bottom_right, color);
}

} // namespace

// CalcTextSize rounds a width up to a whole pixel, so one character would
// measure 8 pixels where it advances 7.27, and the error would add up along a
// line: a whole line is measured instead, and divided.
float character_width() {
    const std::string line(static_cast<std::size_t>(ByteViewCharacters), '0');
    return ImGui::CalcTextSize(line.c_str()).x / ByteViewCharacters;
}

void mark_byte(ImDrawList& draw_list, ImVec2 line_start, float char_width, float line_height,
               std::size_t column, bool next_marked, ImU32 color) {
    const std::size_t hex = hex_column(column);
    const std::size_t ascii = ascii_column(column);
    const bool joined = next_marked && (column + 1 < BytesPerLine);
    const std::size_t hex_count = joined ? (hex_column(column + 1) - hex) : 2;
    const std::size_t ascii_count = joined ? (ascii_column(column + 1) - ascii) : 1;
    fill_characters(draw_list, line_start, char_width, line_height, hex, hex_count, color);
    fill_characters(draw_list, line_start, char_width, line_height, ascii, ascii_count, color);
}

} // namespace netsim::designer
