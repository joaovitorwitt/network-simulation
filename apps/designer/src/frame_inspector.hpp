#pragma once

// The pure parts of the packet inspector (#31): which field a byte belongs to,
// and the byte view's text. No ImGui here, so designer_tests can check them.
//
// The inspector shows a frame twice, as Wireshark does: as a tree of fields
// (the Dissection from <netsim/dissect.hpp>) and as a hexadecimal dump. The
// two views are linked: selecting a field highlights its bytes, and clicking
// a byte selects the field it belongs to.
//
// The byte view has one line per 16 bytes, in a monospace font, so that every
// byte has a fixed column and the panel can find it under the mouse:
//
//     0000  00 00 5e 00 53 02 00 00  5e 00 53 01 08 00 45 00   ..^.S... ^.S...E.
//     ^     ^                        ^                         ^
//     |     hex_column(0) = 6        hex_column(8) = 31        ascii_column(0) = 57
//     offset of the line's first byte, in hexadecimal
//
// A gap splits each half of the line, as in Wireshark's bytes pane. Bytes that
// are not printable ASCII show as '.'.

#include <netsim/dissect.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace netsim::designer {

// --- From bytes to fields -------------------------------------------------------

// The index, in dissection.nodes, of the field that `byte` (an offset in the
// frame) belongs to: the deepest node that covers it. Among nodes equally
// deep, the shortest, then the first. Two fields can share a byte: version and
// header length both live in byte 14; the first, version, is chosen.
//
// Empty when no node covers the byte (a dissection that stopped early).
[[nodiscard]] std::optional<std::size_t> node_at_byte(const Dissection& dissection,
                                                      std::size_t byte);

// The index just past the node's subtree: its children are the nodes from
// index + 1 up to (not including) this one.
[[nodiscard]] std::size_t subtree_end(const Dissection& dissection, std::size_t index);

// Whether `node` is `ancestor` itself or one of its descendants.
[[nodiscard]] bool in_subtree(const Dissection& dissection, std::size_t ancestor, std::size_t node);

// One line of the field tree: the node as Wireshark shows it (node_text), and
// its problem in brackets, unless the value already says it (a wrong checksum
// reads "0x0000 [incorrect, should be 0xb7e0]"). The panel also draws a node
// with a problem in red, but the text alone must tell.
[[nodiscard]] std::string inspector_line(const DissectionNode& node);

// --- The byte view --------------------------------------------------------------

inline constexpr std::size_t BytesPerLine = 16;

// How many lines a frame of `size` bytes takes: one per 16 bytes, rounded up.
[[nodiscard]] std::size_t byte_view_line_count(std::size_t size);

// The character where byte `column` (0 to 15) of a line starts: its first
// hexadecimal digit, or its character on the right.
[[nodiscard]] std::size_t hex_column(std::size_t column);
[[nodiscard]] std::size_t ascii_column(std::size_t column);

// The byte (0 to 15) of a line drawn at character `character`, in its hex
// digits or its character on the right; empty for the offset, the gaps and
// the spaces between bytes.
[[nodiscard]] std::optional<std::size_t> column_at_character(std::size_t character);

// One line of the byte view: the offset, the bytes in hexadecimal, and the
// same bytes as characters. A short last line is padded with spaces, so its
// characters stay in their column.
//
// line must be less than byte_view_line_count(frame.size()).
[[nodiscard]] std::string byte_view_line(std::span<const std::uint8_t> frame, std::size_t line);

} // namespace netsim::designer
