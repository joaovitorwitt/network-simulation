#pragma once

// A frame described field by field, as Wireshark's packet details pane does,
// and in one line, as its packet list does. The packet inspector (#31) draws
// the fields and highlights their bytes; the CLI prints the one-line summaries.
//
// The fields form a tree, stored as a flat list in display order. Each node
// knows its depth, so the tree is drawn by indenting, and its children are the
// nodes right after it with a greater depth:
//
//     depth  label                        value                            offset  length
//         0  Ethernet II                  Src: 00:00:5e:00:53:01, Dst: ...      0      14
//         1  Destination                  ff:ff:ff:ff:ff:ff                     0       6
//         1  Source                       00:00:5e:00:53:01                     6       6
//         1  Type                         ARP (0x0806)                         12       2
//         1  Padding                      000000000000000000000000000000...    42      18
//         0  Address Resolution Protocol  request                              14      28
//         1  Hardware type                Ethernet (1)                         14       2
//       ...
//
// Offsets count from the start of the frame, so the inspector highlights
// bytes directly. A node that covers only some bits of its bytes says which
// ones in bits, as Wireshark does: version and header length share byte 14,
// "0100 ...." and ".... 0101".
//
// As in Wireshark, the padding of a short frame belongs to Ethernet, so it is
// a child of "Ethernet II", even though its bytes come after the ARP packet.
//
// Layers understood: Ethernet II, ARP for Ethernet and IPv4, IPv4, ICMP (echo
// and the errors destination unreachable and time exceeded in full, the
// common header for other types). Anything else is "Data". The packet an
// ICMP error quotes is dissected too, nested one level under the ICMP layer
// as in Wireshark, and its cut-off end is not a problem.
//
// dissect_frame() never fails. With a frame cut short or a field with a wrong
// value it shows what can be read and attaches the problem to the field it is
// about: a wrong checksum to the checksum, a missing byte to the first field
// that needs it. That is why reading and validating are separate steps in
// ipv4.hpp.
//
// Field names follow Wireshark where they are clear ("Time to Live", "Header
// Checksum"), so what is learned here carries over to it.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace netsim {

struct DissectionNode {
    std::uint32_t depth = 0; // 0 for a layer, 1 for its fields, 2 for parts of a field
    std::string label;       // "Time to Live"
    std::string value;       // "64"; may be empty
    std::size_t offset = 0;  // of the first byte, from the start of the frame
    std::size_t length = 0;  // in bytes; 0 only for a field that was cut off entirely
    // The bits of those bytes the field uses, '.' for the others: "0100 ....".
    // Empty when the field uses whole bytes.
    std::string bits;
    // What is wrong with this field, if anything: "incorrect, should be 0xb7e0".
    std::optional<std::string> problem;

    friend bool operator==(const DissectionNode&, const DissectionNode&) = default;
};

// The columns of Wireshark's packet list, without the number and the time,
// which belong to a capture, not to a frame.
struct FrameSummary {
    std::string protocol;    // the innermost layer understood: "ARP", "ICMP"
    std::string source;      // IPv4 address for IPv4, otherwise MAC address
    std::string destination; // same
    std::string info;        // "Who has 192.0.2.2? Tell 192.0.2.1"

    friend bool operator==(const FrameSummary&, const FrameSummary&) = default;
};

struct Dissection {
    std::vector<DissectionNode> nodes;
    FrameSummary summary;
};

// The fields and summary of an Ethernet frame (without preamble and FCS, as
// captured). Never fails, whatever the bytes.
[[nodiscard]] Dissection dissect_frame(std::span<const std::uint8_t> frame);

// One node as one line of text, the way Wireshark shows it:
//
//     "Ethernet II, Src: 00:00:5e:00:53:01, Dst: ff:ff:ff:ff:ff:ff"   (a layer)
//     "Time to Live: 64"                                              (a field)
//     "0100 .... = Version: 4"                                        (some bits)
//
// The problem, if any, is not included.
[[nodiscard]] std::string node_text(const DissectionNode& node);

} // namespace netsim
