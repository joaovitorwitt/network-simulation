#pragma once

// The IPv4 header (RFC 791, section 3.1). Every ping travels inside one. See
// Kurose and Ross, 8th ed., section 4.3.1 "IPv4 Datagram Format".
//
//     offset  bits  field
//          0     4  version: 4
//          0     4  internet header length (IHL), in 32-bit words: 5 without options
//          1     8  DSCP (6 bits) and ECN (2 bits), once "type of service"
//          2    16  total length: header plus payload, in bytes
//          4    16  identification
//          6     3  flags: reserved (0), don't fragment, more fragments
//          6    13  fragment offset, in units of 8 bytes
//          8     8  time to live (TTL)
//          9     8  protocol: 1 ICMP, 6 TCP, 17 UDP
//         10    16  header checksum (Internet checksum over the header only)
//         12    32  source address
//         16    32  destination address
//         20     -  options (IHL > 5), then the payload
//
// The first byte holds two 4-bit fields, and bytes 6-7 hold three flags and a
// 13-bit number. They are packed and unpacked by hand with shifts and masks:
//
//     first byte = (version << 4) | ihl              0x45 = version 4, IHL 5
//     version    = first byte >> 4
//     ihl        = first byte & 0x0F
//
// Writing a packet:
//
//     Ipv4Header header;
//     header.protocol = Ipv4ProtocolIcmp;
//     header.source = my_ip;
//     header.destination = their_ip;
//     Result<std::vector<std::uint8_t>> packet = build_ipv4_packet(header, icmp_bytes);
//
// Reading one is split in two steps, so the inspector can show the fields of a
// broken packet and say what is wrong with it:
//
//     read_ipv4_header()      the fields as received; fails only below 20 bytes
//     validate_ipv4_header()  the checks of RFC 1812, section 5.2.2
//     parse_ipv4_packet()     both, plus the payload: what a host uses
//
// Out of scope for now: writing options (received ones are skipped),
// fragmentation and reassembly. Routers forward packets in router.cpp.

#include <netsim/ipv4_address.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

inline constexpr std::uint8_t Ipv4Version = 4;

// Header size without options: 5 words of 32 bits.
inline constexpr std::size_t Ipv4HeaderSize = 20;
inline constexpr std::uint8_t Ipv4MinHeaderLength = 5; // IHL, in 32-bit words

// The largest packet we build: what fits in one Ethernet frame (its MTU). IPv4
// itself allows 65535 bytes, but bigger packets would need fragmentation.
inline constexpr std::size_t Ipv4MaxPacketSize = 1500;

// The fragment offset field has 13 bits.
inline constexpr std::uint16_t Ipv4MaxFragmentOffset = 0x1FFF;

// The TTL Linux puts in the packets it sends (sysctl net.ipv4.ip_default_ttl).
inline constexpr std::uint8_t Ipv4DefaultTtl = 64;

// Values of the protocol field (IANA "Assigned Internet Protocol Numbers").
inline constexpr std::uint8_t Ipv4ProtocolIcmp = 1;
inline constexpr std::uint8_t Ipv4ProtocolTcp = 6;
inline constexpr std::uint8_t Ipv4ProtocolUdp = 17;

// The fields a sender chooses. Version, header length, total length and
// checksum are not here: build_ipv4_packet() computes them.
struct Ipv4Header {
    std::uint8_t dscp_ecn = 0; // 0: ordinary traffic, no congestion marking
    std::uint16_t identification = 0;
    bool dont_fragment = false;
    bool more_fragments = false;
    std::uint16_t fragment_offset = 0; // in units of 8 bytes, at most 0x1FFF
    std::uint8_t ttl = Ipv4DefaultTtl;
    std::uint8_t protocol = 0;
    Ipv4Address source;
    Ipv4Address destination;

    friend constexpr bool operator==(const Ipv4Header&, const Ipv4Header&) = default;
};

// Every field of a received header, exactly as it arrived, valid or not.
struct ReceivedIpv4Header {
    Ipv4Header header;
    std::uint8_t version = 0;
    std::uint8_t header_length = 0; // IHL, in 32-bit words: multiply by 4 for bytes
    std::uint16_t total_length = 0;
    std::uint16_t checksum = 0; // as received; validate_ipv4_header() checks it
    bool reserved_flag = false; // must be 0 (RFC 791); not checked, as in RFC 1812

    friend constexpr bool operator==(const ReceivedIpv4Header&,
                                     const ReceivedIpv4Header&) = default;
};

// A received packet that passed validation.
struct Ipv4Packet {
    ReceivedIpv4Header received;
    // The bytes after the header (and its options), up to the total length.
    // Points into the parsed buffer, which must outlive it.
    std::span<const std::uint8_t> payload;
};

// A 20-byte header (no options) followed by the payload. The version is 4, the
// header length 5, the total length 20 + payload size, and the checksum is
// computed with internet_checksum().
//
// Fails when the packet would be larger than 1500 bytes, or when the fragment
// offset does not fit in 13 bits.
[[nodiscard]] Result<std::vector<std::uint8_t>>
build_ipv4_packet(const Ipv4Header& header, std::span<const std::uint8_t> payload);

// The fields of the first 20 bytes, without checking any of them. Options, if
// any, are not read. Fails only when there are fewer than 20 bytes.
[[nodiscard]] Result<ReceivedIpv4Header> read_ipv4_header(std::span<const std::uint8_t> bytes);

// The checks of RFC 1812, section 5.2.2, on a header read from bytes (the whole
// packet as received, padding included):
//
//   - the header length is at least 5 words, and all of it was received;
//   - the checksum over the header, options included, is correct;
//   - the version is 4;
//   - the total length is at least the header length;
//   - and, as every receiver must, the total length is not larger than the
//     bytes received (the packet was cut short).
//
// The checksum is checked before the version, in RFC 1812's order: a corrupted
// header says nothing reliable, not even its version.
[[nodiscard]] Result<void> validate_ipv4_header(const ReceivedIpv4Header& header,
                                                std::span<const std::uint8_t> bytes);

// read_ipv4_header() and validate_ipv4_header(), then the payload. The payload
// starts after the options and ends at the total length, so the padding of a
// short Ethernet frame never reaches ICMP or TCP.
[[nodiscard]] Result<Ipv4Packet> parse_ipv4_packet(std::span<const std::uint8_t> bytes);

} // namespace netsim
