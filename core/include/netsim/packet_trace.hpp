#pragma once

// Following one IPv4 packet across the network. A router builds a new Ethernet
// frame around each packet it forwards and changes the TTL and the header
// checksum (Kurose and Ross, 8th ed., 4.3.1 and 6.4.1), so the frames of one
// packet are not equal bytes. What stays the same is the packet's identity
// (RFC 791, 3.2): source, destination, protocol and identification.
//
//     PC-A --- SW-1 --- R-1 --- SW-2 --- PC-B
//          1        2        3        4       one echo request, four transmissions
//
// Every packet a device creates gets a new identification, so a second ping is
// another packet. An ICMP error about a packet is another packet too; it is
// found by the header it quotes.

#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace netsim {

struct PacketId {
    Ipv4Address source;
    Ipv4Address destination;
    std::uint8_t protocol = 0;
    std::uint16_t identification = 0;

    friend constexpr bool operator==(const PacketId&, const PacketId&) = default;
};

// The IPv4 header of an Ethernet frame. Empty when the frame carries no IPv4
// packet, or one whose header cannot be read. The checksum is not checked.
[[nodiscard]] std::optional<ReceivedIpv4Header>
frame_ipv4_header(std::span<const std::uint8_t> frame);

// The identity of the IPv4 packet in a frame. Empty as frame_ipv4_header().
[[nodiscard]] std::optional<PacketId> packet_id(std::span<const std::uint8_t> frame);

// The identity of the packet an ICMP error in this frame is about. Empty when
// the frame is not an ICMP error.
[[nodiscard]] std::optional<PacketId> quoted_packet_id(std::span<const std::uint8_t> frame);

// The transmissions that carry this packet, from record[first] on: their
// indices, in the record's order, which is time order. Dropped ones included.
[[nodiscard]] std::vector<std::size_t> find_packet(std::span<const Transmission> record,
                                                   const PacketId& id, std::size_t first = 0);

// The same for the ICMP errors about this packet.
[[nodiscard]] std::vector<std::size_t> find_errors_about(std::span<const Transmission> record,
                                                         const PacketId& id, std::size_t first = 0);

} // namespace netsim
