#include "frame_inspector.hpp"

#include <netsim/assert.hpp>
#include <netsim/dissect.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace netsim::designer {

namespace {

// "0000  ": four hexadecimal digits of offset, then two spaces.
constexpr std::size_t OffsetWidth = 6;
// Each byte takes "xx ", three characters; one more space after the 8th.
constexpr std::size_t HexByteWidth = 3;
constexpr std::size_t HalfLine = BytesPerLine / 2;
// Where the characters start: after the hex area, then two more spaces.
constexpr std::size_t AsciiStart = OffsetWidth + (HexByteWidth * BytesPerLine) + 1 + 2;

constexpr std::string_view HexDigits = "0123456789abcdef";

// 0 for the first half of a line, 1 for the second: the gap in the middle.
std::size_t gap_before(std::size_t column) {
    return (column >= HalfLine) ? 1 : 0;
}

void append_hex_byte(std::string& text, std::uint8_t byte) {
    text += HexDigits[byte >> 4U];
    text += HexDigits[byte & 0x0FU];
}

// Printable ASCII as itself, everything else as '.', as Wireshark does.
char shown_character(std::uint8_t byte) {
    constexpr std::uint8_t FirstPrintable = 0x20;
    constexpr std::uint8_t LastPrintable = 0x7e;
    return ((byte >= FirstPrintable) && (byte <= LastPrintable)) ? static_cast<char>(byte) : '.';
}

} // namespace

std::optional<std::size_t> node_at_byte(const Dissection& dissection, std::size_t byte) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < dissection.nodes.size(); ++i) {
        const DissectionNode& node = dissection.nodes[i];
        if ((byte < node.offset) || (byte - node.offset >= node.length)) {
            continue; // also skips nodes of length 0, which cover no byte
        }
        if (!best) {
            best = i;
            continue;
        }
        const DissectionNode& chosen = dissection.nodes[*best];
        // Deeper wins; equally deep, shorter wins; otherwise the first stays.
        if ((node.depth > chosen.depth) ||
            ((node.depth == chosen.depth) && (node.length < chosen.length))) {
            best = i;
        }
    }
    return best;
}

std::size_t subtree_end(const Dissection& dissection, std::size_t index) {
    NETSIM_CORE_ASSERT(index < dissection.nodes.size(), "subtree_end: no such node");
    const std::uint32_t depth = dissection.nodes[index].depth;
    std::size_t end = index + 1;
    while ((end < dissection.nodes.size()) && (dissection.nodes[end].depth > depth)) {
        ++end;
    }
    return end;
}

bool in_subtree(const Dissection& dissection, std::size_t ancestor, std::size_t node) {
    return (node >= ancestor) && (node < subtree_end(dissection, ancestor));
}

std::string inspector_line(const DissectionNode& node) {
    std::string text = node_text(node);
    if (node.problem.has_value()) {
        const std::string marked = "[" + *node.problem + "]";
        if (text.find(marked) == std::string::npos) {
            text += ' ';
            text += marked;
        }
    }
    return text;
}

std::size_t byte_view_line_count(std::size_t size) {
    return (size + BytesPerLine - 1) / BytesPerLine;
}

std::size_t hex_column(std::size_t column) {
    NETSIM_CORE_ASSERT(column < BytesPerLine, "hex_column: a line has 16 bytes");
    return OffsetWidth + (HexByteWidth * column) + gap_before(column);
}

std::size_t ascii_column(std::size_t column) {
    NETSIM_CORE_ASSERT(column < BytesPerLine, "ascii_column: a line has 16 bytes");
    return AsciiStart + column + gap_before(column);
}

std::optional<std::size_t> column_at_character(std::size_t character) {
    for (std::size_t column = 0; column < BytesPerLine; ++column) {
        const std::size_t hex = hex_column(column);
        // Both hex digits belong to the byte, not the space after them.
        if ((character == hex) || (character == hex + 1) || (character == ascii_column(column))) {
            return column;
        }
    }
    return std::nullopt;
}

std::string byte_view_line(std::span<const std::uint8_t> frame, std::size_t line) {
    NETSIM_CORE_ASSERT(line < byte_view_line_count(frame.size()), "byte_view_line: no such line");
    const std::size_t first = line * BytesPerLine;
    const std::span<const std::uint8_t> bytes =
        frame.subspan(first, std::min(BytesPerLine, frame.size() - first));

    std::string text;
    text.reserve(AsciiStart + BytesPerLine + 1);
    // The offset: four hexadecimal digits, enough for any Ethernet frame.
    for (unsigned shift = 12;; shift -= 4) {
        text += HexDigits[(first >> shift) & 0x0FU];
        if (shift == 0) {
            break;
        }
    }
    for (std::size_t column = 0; column < bytes.size(); ++column) {
        text.resize(hex_column(column), ' ');
        append_hex_byte(text, bytes[column]);
    }
    for (std::size_t column = 0; column < bytes.size(); ++column) {
        text.resize(ascii_column(column), ' ');
        text += shown_character(bytes[column]);
    }
    return text;
}

} // namespace netsim::designer
