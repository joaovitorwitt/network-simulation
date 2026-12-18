#include <netsim/arp.hpp>
#include <netsim/checksum.hpp>
#include <netsim/dissect.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace netsim {

namespace {

using Bytes = std::span<const std::uint8_t>;
using Nodes = std::vector<DissectionNode>;

// What the layers share while a frame is dissected.
struct Context {
    Bytes frame;
    // A layer was cut short or its lengths do not add up: the summary says
    // "[Malformed Packet]", as Wireshark's does.
    bool malformed = false;
    // Dissecting the packet an ICMP error quotes: it is usually cut short on
    // purpose, which is not a problem, and its summary is not the frame's.
    bool quoted = false;
    FrameSummary summary;
};

// --- Text --------------------------------------------------------------------

// value as `digits` lowercase hexadecimal digits, without "0x": hex(0x806, 4) is
// "0806".
std::string hex(std::uint32_t value, std::size_t digits) {
    constexpr std::string_view HexDigits = "0123456789abcdef";
    std::string text(digits, '0');
    for (std::size_t i = digits; i > 0; --i) {
        text[i - 1] = HexDigits[value & 0xFU];
        value >>= 4U;
    }
    return text;
}

std::string hex16(std::uint16_t value) {
    return "0x" + hex(value, 4);
}

// Bytes as hexadecimal, as Wireshark shows padding and data: "000000...". Long
// runs are cut, since the inspector also shows the bytes themselves.
std::string hex_bytes(Bytes bytes) {
    constexpr std::size_t MaxShown = 32;
    std::string text;
    for (std::size_t i = 0; i < bytes.size() && i < MaxShown; ++i) {
        text += hex(bytes[i], 2);
    }
    if (bytes.size() > MaxShown) {
        text += "...";
    }
    return text;
}

// The bits of a field of `width` bits that `mask` selects, the others as '.',
// in groups of four: bit_pattern(0x45, 0xF0, 8) is "0100 ....".
std::string bit_pattern(std::uint32_t value, std::uint32_t mask, unsigned width) {
    std::string text;
    for (unsigned bit = width; bit > 0; --bit) {
        const std::uint32_t one = 1U << (bit - 1U);
        if ((mask & one) == 0) {
            text += '.';
        } else {
            text += (value & one) != 0 ? '1' : '0';
        }
        if (bit != 1 && (bit - 1) % 4 == 0) {
            text += ' ';
        }
    }
    return text;
}

// A number with its name, as Wireshark writes them: "ARP (0x0806)".
std::string ether_type_text(std::uint16_t type) {
    std::string name = "Unknown";
    if (type == EtherTypeIpv4) {
        name = "IPv4";
    } else if (type == EtherTypeArp) {
        name = "ARP";
    } else if (type == EtherTypeLocalExperimental1) {
        name = "Local Experimental Ethertype 1";
    }
    return name + " (" + hex16(type) + ")";
}

std::string_view ip_protocol_name(std::uint8_t protocol) {
    switch (protocol) {
        case Ipv4ProtocolIcmp:
            return "ICMP";
        case Ipv4ProtocolTcp:
            return "TCP";
        case Ipv4ProtocolUdp:
            return "UDP";
        default:
            return "Unknown";
    }
}

std::string_view icmp_type_name(std::uint8_t type) {
    constexpr std::uint8_t Redirect = 5;
    switch (type) {
        case IcmpTypeEchoReply:
            return "Echo (ping) reply";
        case IcmpTypeDestinationUnreachable:
            return "Destination unreachable";
        case Redirect:
            return "Redirect";
        case IcmpTypeEchoRequest:
            return "Echo (ping) request";
        case IcmpTypeTimeExceeded:
            return "Time-to-live exceeded";
        default:
            return "Unknown";
    }
}

// The codes of the two error messages, named as Wireshark names them.
std::string_view icmp_code_name(std::uint8_t type, std::uint8_t code) {
    if (type == IcmpTypeTimeExceeded) {
        switch (code) {
            case IcmpCodeTtlExceeded:
                return "Time to live exceeded in transit";
            case 1:
                return "Fragment reassembly time exceeded";
            default:
                return "Unknown code";
        }
    }
    switch (code) {
        case IcmpCodeNetworkUnreachable:
            return "Network unreachable";
        case IcmpCodeHostUnreachable:
            return "Host unreachable";
        case IcmpCodeProtocolUnreachable:
            return "Protocol unreachable";
        case IcmpCodePortUnreachable:
            return "Port unreachable";
        default:
            return "Unknown code";
    }
}

// The short name of a DSCP value (RFC 2474, 2597, 3246): class selectors CS0 to
// CS7, assured forwarding AF11 to AF43, expedited forwarding EF.
std::string dscp_name(unsigned dscp) {
    constexpr unsigned ExpeditedForwarding = 46;
    if (dscp % 8 == 0) {
        return "CS" + std::to_string(dscp / 8);
    }
    if (dscp == ExpeditedForwarding) {
        return "EF";
    }
    const unsigned af_class = dscp >> 3U;
    const unsigned drop = (dscp >> 1U) & 0x3U;
    if (af_class >= 1 && af_class <= 4 && drop >= 1 && (dscp & 0x1U) == 0) {
        return "AF" + std::to_string(af_class) + std::to_string(drop);
    }
    return "Unknown";
}

// ECN, the low two bits of the same byte (RFC 3168), short and long.
std::string_view ecn_short_name(unsigned ecn) {
    switch (ecn) {
        case 0:
            return "Not-ECT";
        case 1:
            return "ECT(1)";
        case 2:
            return "ECT(0)";
        default:
            return "CE";
    }
}

std::string_view ecn_long_name(unsigned ecn) {
    switch (ecn) {
        case 0:
            return "Not ECN-Capable Transport";
        case 1:
            return "ECN-Capable Transport codepoint '01'";
        case 2:
            return "ECN-Capable Transport codepoint '10'";
        default:
            return "Congestion Experienced";
    }
}

std::string_view set_text(bool set) {
    return set ? "Set" : "Not set";
}

// The value and status of a checksum field: "0x1c46 [correct]".
struct ChecksumCheck {
    std::string value;
    std::optional<std::string> problem;
};

// covered: the bytes the checksum covers, the field included; field_offset:
// where the field sits in them. An empty span means the bytes were not all
// received, so the checksum cannot be verified.
ChecksumCheck check_checksum(std::uint16_t received, Bytes covered, std::size_t field_offset) {
    ChecksumCheck check;
    check.value = hex16(received);
    if (covered.empty()) {
        check.value += " [unverified]";
        return check;
    }
    // Summed with the received checksum in place, intact bytes give 0.
    if (internet_checksum(covered) == 0) {
        check.value += " [correct]";
        return check;
    }
    // The right value: the checksum computed with the field taken as zero.
    std::vector<std::uint8_t> copy(covered.begin(), covered.end());
    copy[field_offset] = 0;
    copy[field_offset + 1] = 0;
    std::string problem = "incorrect, should be " + hex16(internet_checksum(copy));
    check.value += " [" + problem + "]";
    check.problem = std::move(problem);
    return check;
}

// --- Reading -----------------------------------------------------------------
//
// Every read comes after fits() has checked that its bytes are there.

std::uint16_t u16_at(Bytes bytes, std::size_t offset) {
    return static_cast<std::uint16_t>((unsigned{bytes[offset]} << 8U) | bytes[offset + 1]);
}

std::uint32_t u32_at(Bytes bytes, std::size_t offset) {
    return (std::uint32_t{u16_at(bytes, offset)} << 16U) | u16_at(bytes, offset + 2);
}

MacAddress mac_at(Bytes bytes, std::size_t offset) {
    MacAddress mac;
    std::ranges::copy(bytes.subspan(offset, MacAddressSize), mac.bytes.begin());
    return mac;
}

// --- Nodes -------------------------------------------------------------------

// Adds a node and returns it, to set its bits or problem. The reference is good
// until the next node is added.
DissectionNode& add(Nodes& out, std::uint32_t depth, std::string_view label, std::string value,
                    std::size_t offset, std::size_t length) {
    DissectionNode& node = out.emplace_back();
    node.depth = depth;
    node.label = label;
    node.value = std::move(value);
    node.offset = offset;
    node.length = length;
    return node;
}

// Whether the field [offset, offset + length) ends by `end`. When it does not,
// the field is added with the bytes there are and a problem, and the layer
// stops there: nothing after it can be read.
bool fits(Context& context, Nodes& out, std::uint32_t depth, std::string_view label,
          std::size_t offset, std::size_t length, std::size_t end) {
    if (offset + length <= end) {
        return true;
    }
    const std::size_t present = offset < end ? end - offset : 0;
    std::string problem = "cut short: needs " + std::to_string(length) + " bytes, " +
                          std::to_string(present) + " received";
    add(out, depth, label, "", offset, present).problem = std::move(problem);
    context.malformed = true;
    return false;
}

// Bytes no layer understands, as Wireshark's "Data" protocol shows them.
void add_data(Nodes& out, std::uint32_t depth, Bytes frame, std::size_t from, std::size_t to) {
    if (from >= to) {
        return;
    }
    const std::size_t length = to - from;
    add(out, depth, "Data (" + std::to_string(length) + " bytes)", "", from, length);
    add(out, depth + 1, "Data", hex_bytes(frame.subspan(from, length)), from, length);
}

// --- ICMP (RFC 792) ----------------------------------------------------------

std::size_t dissect_ipv4(Context& context, Nodes& out, std::size_t start, std::size_t end);

// The packet an error quotes, as Wireshark shows it: an IPv4 layer and its
// payload nested under the ICMP layer, one level deeper. Its summary is not
// the frame's, and a quote cut short is no problem.
void dissect_quoted_packet(const Context& context, Nodes& out, std::size_t start, std::size_t end) {
    Context quoted;
    quoted.frame = context.frame;
    quoted.quoted = true;
    Nodes nodes;
    dissect_ipv4(quoted, nodes, start, end);
    for (DissectionNode& node : nodes) {
        ++node.depth;
        out.push_back(std::move(node));
    }
}

// The message is [start, end). complete: all of it was received, so its
// checksum can be verified.
void dissect_icmp(Context& context, Nodes& out, std::size_t start, std::size_t end,
                  std::uint8_t ttl, bool complete) {
    const Bytes frame = context.frame;
    context.summary.protocol = "ICMP";
    add(out, 0, "Internet Control Message Protocol", "", start, end - start);

    if (!fits(context, out, 1, "Type", start, 1, end)) {
        return;
    }
    const std::uint8_t type = frame[start];
    const std::string name{icmp_type_name(type)};
    add(out, 1, "Type", std::to_string(type) + " (" + name + ")", start, 1);
    context.summary.info = name;

    if (!fits(context, out, 1, "Code", start + 1, 1, end)) {
        return;
    }
    const std::uint8_t code = frame[start + 1];
    const bool is_error = type == IcmpTypeDestinationUnreachable || type == IcmpTypeTimeExceeded;
    if (is_error) {
        const std::string code_name{icmp_code_name(type, code)};
        add(out, 1, "Code", std::to_string(code) + " (" + code_name + ")", start + 1, 1);
        // "Time-to-live exceeded (Time to live exceeded in transit)"
        context.summary.info = name + " (" + code_name + ")";
    } else {
        add(out, 1, "Code", std::to_string(code), start + 1, 1);
    }

    if (!fits(context, out, 1, "Checksum", start + 2, 2, end)) {
        return;
    }
    const Bytes message = complete ? frame.subspan(start, end - start) : Bytes{};
    ChecksumCheck checksum = check_checksum(u16_at(frame, start + 2), message, 2);
    add(out, 1, "Checksum", std::move(checksum.value), start + 2, 2).problem =
        std::move(checksum.problem);

    if (is_error) {
        if (!fits(context, out, 1, "Unused", start + 4, 4, end)) {
            return;
        }
        add(out, 1, "Unused", hex(u32_at(frame, start + 4), 8), start + 4, 4);
        // An error inside a quote would quote further: shown as bytes.
        if (context.quoted) {
            add_data(out, 1, frame, start + IcmpHeaderSize, end);
        } else if (start + IcmpHeaderSize < end) {
            dissect_quoted_packet(context, out, start + IcmpHeaderSize, end);
        }
        return;
    }

    if (type != IcmpTypeEchoRequest && type != IcmpTypeEchoReply) {
        if (!fits(context, out, 1, "Rest of header", start + 4, 4, end)) {
            return;
        }
        add(out, 1, "Rest of header", "0x" + hex(u32_at(frame, start + 4), 8), start + 4, 4);
        add_data(out, 1, frame, start + IcmpHeaderSize, end);
        return;
    }

    if (!fits(context, out, 1, "Identifier", start + 4, 2, end)) {
        return;
    }
    const std::uint16_t identifier = u16_at(frame, start + 4);
    add(out, 1, "Identifier", std::to_string(identifier) + " (" + hex16(identifier) + ")",
        start + 4, 2);

    if (!fits(context, out, 1, "Sequence Number", start + 6, 2, end)) {
        return;
    }
    const std::uint16_t sequence = u16_at(frame, start + 6);
    add(out, 1, "Sequence Number", std::to_string(sequence) + " (" + hex16(sequence) + ")",
        start + 6, 2);
    add_data(out, 1, frame, start + IcmpHeaderSize, end);

    // Wireshark pads the type to 20 characters, so the columns line up:
    // "Echo (ping) request  id=..." and "Echo (ping) reply    id=...".
    constexpr std::size_t TypeColumn = 20;
    std::string info = name;
    info.resize(std::max(info.size(), TypeColumn), ' ');
    info += " id=" + hex16(identifier) + ", seq=" + std::to_string(sequence) +
            ", ttl=" + std::to_string(ttl);
    context.summary.info = std::move(info);
}

// --- IPv4 (RFC 791, section 3.1) ----------------------------------------------

// The packet starts at `start`; the bytes received end at `end`. Returns where
// the packet ends in the frame: the bytes after it are padding.
std::size_t dissect_ipv4(Context& context, Nodes& out, std::size_t start, std::size_t end) {
    const Bytes frame = context.frame;
    context.summary.protocol = "IPv4";
    context.summary.info.clear();
    const std::size_t layer = out.size();
    add(out, 0, "Internet Protocol Version 4", "", start, std::min(Ipv4HeaderSize, end - start));

    // Byte 0: version and header length, four bits each.
    if (!fits(context, out, 1, "Version", start, 1, end)) {
        return end;
    }
    const unsigned first = frame[start];
    const unsigned version = first >> 4U;
    const unsigned words = first & 0x0FU;
    const std::size_t header_bytes = std::size_t{words} * 4U;
    {
        DissectionNode& node = add(out, 1, "Version", std::to_string(version), start, 1);
        node.bits = bit_pattern(first, 0xF0U, 8);
        if (version != Ipv4Version) {
            node.problem = "expected 4";
        }
    }
    {
        std::string value = std::to_string(header_bytes) + " bytes (" + std::to_string(words) + ")";
        DissectionNode& node = add(out, 1, "Header Length", std::move(value), start, 1);
        node.bits = bit_pattern(first, 0x0FU, 8);
        if (words < Ipv4MinHeaderLength) {
            node.problem = "less than 5 words (20 bytes)";
        }
    }

    // Byte 1: DSCP in the high six bits, ECN in the low two.
    if (!fits(context, out, 1, "Differentiated Services Field", start + 1, 1, end)) {
        return end;
    }
    const unsigned services = frame[start + 1];
    const unsigned dscp = services >> 2U;
    const unsigned ecn = services & 0x3U;
    {
        std::string value = "0x" + hex(services, 2) + " (DSCP: " + dscp_name(dscp) +
                            ", ECN: " + std::string{ecn_short_name(ecn)} + ")";
        add(out, 1, "Differentiated Services Field", std::move(value), start + 1, 1);
        std::string dscp_value = dscp == 0 ? "Default" : dscp_name(dscp);
        dscp_value += " (" + std::to_string(dscp) + ")";
        add(out, 2, "Differentiated Services Codepoint", std::move(dscp_value), start + 1, 1).bits =
            bit_pattern(services, 0xFCU, 8);
        std::string ecn_value = std::string{ecn_long_name(ecn)} + " (" + std::to_string(ecn) + ")";
        add(out, 2, "Explicit Congestion Notification", std::move(ecn_value), start + 1, 1).bits =
            bit_pattern(services, 0x03U, 8);
    }

    if (!fits(context, out, 1, "Total Length", start + 2, 2, end)) {
        return end;
    }
    const std::uint16_t total_length = u16_at(frame, start + 2);
    const std::size_t received = end - start;
    {
        DissectionNode& node =
            add(out, 1, "Total Length", std::to_string(total_length), start + 2, 2);
        if (words >= Ipv4MinHeaderLength && total_length < header_bytes) {
            node.problem =
                "less than the header length (" + std::to_string(header_bytes) + " bytes)";
        } else if (total_length > received && !context.quoted) {
            node.problem = "more than the " + std::to_string(received) + " bytes received";
            context.malformed = true;
        }
    }

    if (!fits(context, out, 1, "Identification", start + 4, 2, end)) {
        return end;
    }
    const std::uint16_t identification = u16_at(frame, start + 4);
    add(out, 1, "Identification",
        hex16(identification) + " (" + std::to_string(identification) + ")", start + 4, 2);

    // Bytes 6 and 7: three flags, then the fragment offset in 13 bits.
    if (!fits(context, out, 1, "Flags", start + 6, 1, end)) {
        return end;
    }
    const unsigned flags_byte = frame[start + 6];
    const bool reserved = (flags_byte & 0x80U) != 0;
    const bool dont_fragment = (flags_byte & 0x40U) != 0;
    const bool more_fragments = (flags_byte & 0x20U) != 0;
    {
        std::string value = "0x" + hex(flags_byte >> 5U, 1);
        if (reserved) {
            value += ", Reserved bit";
        }
        if (dont_fragment) {
            value += ", Don't fragment";
        }
        if (more_fragments) {
            value += ", More fragments";
        }
        add(out, 1, "Flags", std::move(value), start + 6, 1).bits =
            bit_pattern(flags_byte, 0xE0U, 8);
        DissectionNode& reserved_node =
            add(out, 2, "Reserved bit", std::string{set_text(reserved)}, start + 6, 1);
        reserved_node.bits = bit_pattern(flags_byte, 0x80U, 8);
        if (reserved) {
            reserved_node.problem = "must be 0 (RFC 791)";
        }
        add(out, 2, "Don't fragment", std::string{set_text(dont_fragment)}, start + 6, 1).bits =
            bit_pattern(flags_byte, 0x40U, 8);
        add(out, 2, "More fragments", std::string{set_text(more_fragments)}, start + 6, 1).bits =
            bit_pattern(flags_byte, 0x20U, 8);
    }

    if (!fits(context, out, 1, "Fragment Offset", start + 6, 2, end)) {
        return end;
    }
    const unsigned flags_and_offset = u16_at(frame, start + 6);
    const unsigned fragment_offset = flags_and_offset & 0x1FFFU;
    {
        // The field counts units of 8 bytes; Wireshark shows the offset in bytes.
        std::string value = std::to_string(fragment_offset * 8U);
        if (fragment_offset != 0) {
            value += " (" + std::to_string(fragment_offset) + " units of 8 bytes)";
        }
        add(out, 1, "Fragment Offset", std::move(value), start + 6, 2).bits =
            bit_pattern(flags_and_offset, 0x1FFFU, 16);
    }

    if (!fits(context, out, 1, "Time to Live", start + 8, 1, end)) {
        return end;
    }
    const std::uint8_t ttl = frame[start + 8];
    add(out, 1, "Time to Live", std::to_string(ttl), start + 8, 1);

    if (!fits(context, out, 1, "Protocol", start + 9, 1, end)) {
        return end;
    }
    const std::uint8_t protocol = frame[start + 9];
    const std::string protocol_text =
        std::string{ip_protocol_name(protocol)} + " (" + std::to_string(protocol) + ")";
    add(out, 1, "Protocol", protocol_text, start + 9, 1);

    if (!fits(context, out, 1, "Header Checksum", start + 10, 2, end)) {
        return end;
    }
    // The checksum covers the whole header, options included. It can be checked
    // only when the header length makes sense and all of it was received.
    const bool header_complete = words >= Ipv4MinHeaderLength && header_bytes <= received;
    const Bytes header = header_complete ? frame.subspan(start, header_bytes) : Bytes{};
    ChecksumCheck checksum = check_checksum(u16_at(frame, start + 10), header, 10);
    add(out, 1, "Header Checksum", std::move(checksum.value), start + 10, 2).problem =
        std::move(checksum.problem);

    if (!fits(context, out, 1, "Source Address", start + 12, 4, end)) {
        return end;
    }
    const std::string source = to_string(Ipv4Address{u32_at(frame, start + 12)});
    add(out, 1, "Source Address", source, start + 12, 4);
    context.summary.source = source;

    if (!fits(context, out, 1, "Destination Address", start + 16, 4, end)) {
        return end;
    }
    const std::string destination = to_string(Ipv4Address{u32_at(frame, start + 16)});
    add(out, 1, "Destination Address", destination, start + 16, 4);
    context.summary.destination = destination;
    out[layer].value = "Src: " + source + ", Dst: " + destination;

    if (words < Ipv4MinHeaderLength) {
        // No way to know where the payload starts.
        add_data(out, 0, frame, start + Ipv4HeaderSize, end);
        return end;
    }
    if (header_bytes > Ipv4HeaderSize) {
        const std::size_t options_length = header_bytes - Ipv4HeaderSize;
        if (!fits(context, out, 1, "Options", start + Ipv4HeaderSize, options_length, end)) {
            return end;
        }
        add(out, 1, "Options", "(" + std::to_string(options_length) + " bytes)",
            start + Ipv4HeaderSize, options_length);
        out[layer].length = header_bytes;
    }
    const std::size_t payload_start = start + header_bytes;
    if (total_length < header_bytes) {
        // No way to know where the packet ends.
        add_data(out, 0, frame, payload_start, end);
        return end;
    }
    const std::size_t packet_end = std::min(start + total_length, end);

    if (more_fragments || fragment_offset != 0) {
        // A piece of a bigger packet; reassembly is out of scope.
        add_data(out, 0, frame, payload_start, packet_end);
        context.summary.info =
            "Fragmented IP protocol (proto=" + std::string{ip_protocol_name(protocol)} + " " +
            std::to_string(protocol) + ", off=" + std::to_string(fragment_offset * 8U) +
            ", ID=" + hex(identification, 4) + ")";
        return packet_end;
    }
    if (protocol == Ipv4ProtocolIcmp) {
        // Wireshark does not check the checksum of the ICMP inside a quote.
        const bool complete = total_length <= received && !context.quoted;
        dissect_icmp(context, out, payload_start, packet_end, ttl, complete);
        return packet_end;
    }
    add_data(out, 0, frame, payload_start, packet_end);
    context.summary.info = "Protocol " + protocol_text;
    return packet_end;
}

// --- ARP (RFC 826) -------------------------------------------------------------

// Returns where the packet ends in the frame: the bytes after it are padding.
std::size_t dissect_arp(Context& context, Nodes& out, std::size_t start) {
    const Bytes frame = context.frame;
    const std::size_t end = frame.size();
    context.summary.protocol = "ARP";
    context.summary.info.clear();
    const std::size_t layer = out.size();
    add(out, 0, "Address Resolution Protocol", "", start, std::min(ArpPacketSize, end - start));

    if (!fits(context, out, 1, "Hardware type", start, 2, end)) {
        return end;
    }
    const std::uint16_t hardware = u16_at(frame, start);
    const bool is_ethernet = hardware == ArpHardwareTypeEthernet;
    {
        std::string value = is_ethernet ? "Ethernet" : "Unknown";
        value += " (" + std::to_string(hardware) + ")";
        DissectionNode& node = add(out, 1, "Hardware type", std::move(value), start, 2);
        if (!is_ethernet) {
            node.problem = "only Ethernet (1) is understood";
        }
    }

    if (!fits(context, out, 1, "Protocol type", start + 2, 2, end)) {
        return end;
    }
    const std::uint16_t protocol = u16_at(frame, start + 2);
    const bool is_ipv4 = protocol == EtherTypeIpv4;
    {
        DissectionNode& node =
            add(out, 1, "Protocol type", ether_type_text(protocol), start + 2, 2);
        if (!is_ipv4) {
            node.problem = "only IPv4 (0x0800) is understood";
        }
    }

    if (!fits(context, out, 1, "Hardware size", start + 4, 1, end)) {
        return end;
    }
    const std::uint8_t hardware_size = frame[start + 4];
    {
        DissectionNode& node =
            add(out, 1, "Hardware size", std::to_string(hardware_size), start + 4, 1);
        if (hardware_size != MacAddressSize) {
            node.problem = "expected 6";
        }
    }

    if (!fits(context, out, 1, "Protocol size", start + 5, 1, end)) {
        return end;
    }
    const std::uint8_t protocol_size = frame[start + 5];
    {
        DissectionNode& node =
            add(out, 1, "Protocol size", std::to_string(protocol_size), start + 5, 1);
        if (protocol_size != Ipv4AddressSize) {
            node.problem = "expected 4";
        }
    }

    if (!fits(context, out, 1, "Opcode", start + 6, 2, end)) {
        return end;
    }
    const std::uint16_t operation = u16_at(frame, start + 6);
    std::string operation_name = "unknown";
    if (operation == ArpOperationRequest) {
        operation_name = "request";
    } else if (operation == ArpOperationReply) {
        operation_name = "reply";
    }
    add(out, 1, "Opcode", operation_name + " (" + std::to_string(operation) + ")", start + 6, 2);
    out[layer].label += " (" + operation_name + ")";

    if (!is_ethernet || !is_ipv4 || hardware_size != MacAddressSize ||
        protocol_size != Ipv4AddressSize) {
        // The addresses have other sizes or meanings: show them as bytes.
        add_data(out, 1, frame, start + 8, end);
        return end;
    }

    if (!fits(context, out, 1, "Sender MAC address", start + 8, MacAddressSize, end)) {
        return end;
    }
    const std::string sender_mac = to_string(mac_at(frame, start + 8));
    add(out, 1, "Sender MAC address", sender_mac, start + 8, MacAddressSize);

    if (!fits(context, out, 1, "Sender IP address", start + 14, Ipv4AddressSize, end)) {
        return end;
    }
    const std::string sender_ip = to_string(Ipv4Address{u32_at(frame, start + 14)});
    add(out, 1, "Sender IP address", sender_ip, start + 14, Ipv4AddressSize);

    if (!fits(context, out, 1, "Target MAC address", start + 18, MacAddressSize, end)) {
        return end;
    }
    add(out, 1, "Target MAC address", to_string(mac_at(frame, start + 18)), start + 18,
        MacAddressSize);

    if (!fits(context, out, 1, "Target IP address", start + 24, Ipv4AddressSize, end)) {
        return end;
    }
    const std::string target_ip = to_string(Ipv4Address{u32_at(frame, start + 24)});
    add(out, 1, "Target IP address", target_ip, start + 24, Ipv4AddressSize);

    if (operation == ArpOperationRequest) {
        context.summary.info = "Who has " + target_ip + "? Tell " + sender_ip;
    } else if (operation == ArpOperationReply) {
        context.summary.info = sender_ip + " is at " + sender_mac;
    } else {
        context.summary.info = "Unknown ARP opcode " + hex16(operation);
    }
    return start + ArpPacketSize;
}

// --- Ethernet II -----------------------------------------------------------------

Nodes dissect_ethernet(Context& context) {
    const Bytes frame = context.frame;
    const std::size_t end = frame.size();
    Nodes nodes;
    context.summary.protocol = "Ethernet";
    add(nodes, 0, "Ethernet II", "", 0, std::min(EthernetHeaderSize, end));

    if (!fits(context, nodes, 1, "Destination", 0, MacAddressSize, end)) {
        return nodes;
    }
    const std::string destination = to_string(mac_at(frame, 0));
    add(nodes, 1, "Destination", destination, 0, MacAddressSize);
    context.summary.destination = destination;

    if (!fits(context, nodes, 1, "Source", MacAddressSize, MacAddressSize, end)) {
        return nodes;
    }
    const std::string source = to_string(mac_at(frame, MacAddressSize));
    add(nodes, 1, "Source", source, MacAddressSize, MacAddressSize);
    context.summary.source = source;
    nodes.front().value = "Src: " + source + ", Dst: " + destination;

    constexpr std::size_t TypeOffset = 12;
    if (!fits(context, nodes, 1, "Type", TypeOffset, 2, end)) {
        return nodes;
    }
    const std::uint16_t type = u16_at(frame, TypeOffset);
    {
        DissectionNode& node = add(nodes, 1, "Type", ether_type_text(type), TypeOffset, 2);
        if (type < EtherTypeMinimum) {
            node.problem = "below 0x0600: an IEEE 802.3 length, not an EtherType";
        }
    }
    // Wireshark's packet list shows an EtherType it does not know as a number.
    context.summary.protocol = hex16(type);
    context.summary.info = "Ethernet II";

    // The payload's nodes come after the padding, which is a field of Ethernet,
    // so they are collected apart first.
    Nodes payload;
    std::size_t payload_end = end;
    if (type == EtherTypeArp) {
        payload_end = dissect_arp(context, payload, EthernetHeaderSize);
    } else if (type == EtherTypeIpv4) {
        payload_end = dissect_ipv4(context, payload, EthernetHeaderSize, end);
    } else {
        add_data(payload, 0, frame, EthernetHeaderSize, end);
    }
    if (payload_end < end) {
        add(nodes, 1, "Padding", hex_bytes(frame.subspan(payload_end)), payload_end,
            end - payload_end);
    }
    std::ranges::move(payload, std::back_inserter(nodes));
    return nodes;
}

} // namespace

Dissection dissect_frame(std::span<const std::uint8_t> frame) {
    Context context;
    context.frame = frame;
    Dissection dissection;
    dissection.nodes = dissect_ethernet(context);
    dissection.summary = std::move(context.summary);
    if (context.malformed) {
        std::string& info = dissection.summary.info;
        info += info.empty() ? "[Malformed Packet]" : " [Malformed Packet]";
    }
    return dissection;
}

std::string node_text(const DissectionNode& node) {
    std::string text;
    if (!node.bits.empty()) {
        text = node.bits + " = ";
    }
    text += node.label;
    if (!node.value.empty()) {
        text += node.depth == 0 ? ", " : ": ";
        text += node.value;
    }
    return text;
}

} // namespace netsim
