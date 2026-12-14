#pragma once

// ARP packets for Ethernet and IPv4 (RFC 826). ARP answers "which MAC address
// has this IP address?": a host broadcasts a request, and the owner of the
// address replies to it directly. See Kurose and Ross, 8th ed., section 6.4.1.
//
//     offset  size  field
//          0     2  hardware type: 1, Ethernet
//          2     2  protocol type: 0x0800, IPv4
//          4     1  hardware address length: 6
//          5     1  protocol address length: 4
//          6     2  operation: 1 request, 2 reply
//          8     6  sender MAC address
//         14     4  sender IPv4 address
//         18     6  target MAC address (all zeros in a request)
//         24     4  target IPv4 address
//
// 28 bytes in all. They travel in an Ethernet frame with EtherType 0x0806,
// padded to the 46-byte minimum payload, so an ARP frame is 60 bytes.
//
//     const ArpPacket request = make_arp_request(my_mac, my_ip, wanted_ip);
//     std::vector<std::uint8_t> bytes = build_arp_packet(request);
//
//     Result<ArpPacket> parsed = parse_arp_packet(frame.payload);
//     if (!parsed) { ... }                  // malformed or not Ethernet/IPv4: drop it

#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

inline constexpr std::uint16_t ArpHardwareTypeEthernet = 1;
inline constexpr std::uint16_t ArpOperationRequest = 1;
inline constexpr std::uint16_t ArpOperationReply = 2;
inline constexpr std::size_t ArpPacketSize = 28;

struct ArpPacket {
    // Kept as a number, not an enum: a packet with another operation still
    // parses, and the receiver decides to ignore it.
    std::uint16_t operation = 0;
    MacAddress sender_mac;
    Ipv4Address sender_ip;
    MacAddress target_mac;
    Ipv4Address target_ip;

    friend constexpr bool operator==(const ArpPacket&, const ArpPacket&) = default;
};

// A request from sender_mac / sender_ip asking who has target_ip. The target
// MAC is all zeros, which is what Linux sends (ADR-0012); RFC 826 leaves it
// open, since the sender does not know it yet.
[[nodiscard]] constexpr ArpPacket make_arp_request(const MacAddress& sender_mac,
                                                   Ipv4Address sender_ip, Ipv4Address target_ip) {
    return ArpPacket{ArpOperationRequest, sender_mac, sender_ip, MacAddress{}, target_ip};
}

// The 28 bytes of the packet. Cannot fail: every field has a fixed size.
[[nodiscard]] std::vector<std::uint8_t> build_arp_packet(const ArpPacket& packet);

// Reads the first 28 bytes. Bytes after them are ignored: they are the padding
// that fills the Ethernet frame to its minimum size.
//
// Fails when there are fewer than 28 bytes, or when the packet is not ARP for
// Ethernet and IPv4: hardware type other than 1, protocol type other than
// 0x0800, or address lengths other than 6 and 4. Any operation value parses.
[[nodiscard]] Result<ArpPacket> parse_arp_packet(std::span<const std::uint8_t> bytes);

} // namespace netsim
