#pragma once

// Ethernet II frames (RFC 894), the unit that travels on every cable in
// version 1. See Kurose and Ross, 8th ed., section 6.4.2.
//
//     offset  size  field
//          0     6  destination MAC address
//          6     6  source MAC address
//         12     2  EtherType: which protocol the payload holds (0x0800 IPv4)
//         14  46..1500  payload, padded with zeros up to 46 bytes
//
// The preamble and the frame check sequence (CRC) are not stored: network
// cards add and remove them, and captures (Wireshark, pcap) do not show them.
// So the smallest frame here is 60 bytes, not the 64 of the standard.
//
//     EthernetHeader header{BroadcastMac, my_mac, EtherTypeArp};
//     Result<std::vector<std::uint8_t>> frame = build_ethernet_frame(header, arp_bytes);
//
//     Result<EthernetFrame> parsed = parse_ethernet_frame(received);
//     if (!parsed) { ... }                  // malformed: drop it
//     parsed.value().payload;               // points into `received`
//
// Fields are read and written byte by byte (ByteReader, ByteWriter): no struct
// is ever copied over packet memory (ADR-0008).

#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

// EtherType values (IEEE registry; RFC 9542 for the experimental ones).
inline constexpr std::uint16_t EtherTypeIpv4 = 0x0800;
inline constexpr std::uint16_t EtherTypeArp = 0x0806;
// "Local Experimental Ethertype 1": free for tests and experiments, never
// assigned to a real protocol. Milestone 1 sends test frames with it.
inline constexpr std::uint16_t EtherTypeLocalExperimental1 = 0x88B5;

// Values below this in the type field are not EtherTypes: up to 1500 (0x05DC)
// it is the length of an IEEE 802.3 frame, and 1501 to 1535 is undefined.
inline constexpr std::uint16_t EtherTypeMinimum = 0x0600;

inline constexpr std::size_t EthernetHeaderSize = 14;
inline constexpr std::size_t EthernetMinPayloadSize = 46;
inline constexpr std::size_t EthernetMaxPayloadSize = 1500;
// Header plus the smallest payload: the shortest frame a sender puts on the
// cable (without the 4-byte frame check sequence).
inline constexpr std::size_t EthernetMinFrameSize = EthernetHeaderSize + EthernetMinPayloadSize;

struct EthernetHeader {
    MacAddress destination;
    MacAddress source;
    std::uint16_t ether_type = 0;

    friend constexpr bool operator==(const EthernetHeader&, const EthernetHeader&) = default;
};

// A parsed frame. payload points into the buffer given to parse_ethernet_frame
// and is valid only as long as that buffer.
struct EthernetFrame {
    EthernetHeader header;
    std::span<const std::uint8_t> payload;
};

// The bytes of a frame: header, payload, then zeros until the frame is 60
// bytes. Fails when the payload is longer than 1500 bytes or when ether_type is
// below 0x0600 (it would be read back as an 802.3 length).
[[nodiscard]] Result<std::vector<std::uint8_t>>
build_ethernet_frame(const EthernetHeader& header, std::span<const std::uint8_t> payload);

// Splits a frame into its header and payload. The payload includes any padding:
// Ethernet II has no length field, so padding cannot be told apart from data,
// and the protocol above (IPv4, ARP) knows its own length.
//
// Fails when the frame is shorter than 14 bytes or when the type field is
// below 0x0600 (802.3 frames are not supported). Frames shorter than 60 bytes
// are accepted: a capture taken on the sending machine shows them before the
// card pads them (ADR-0008).
[[nodiscard]] Result<EthernetFrame> parse_ethernet_frame(std::span<const std::uint8_t> frame);

} // namespace netsim
