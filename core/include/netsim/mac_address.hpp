#pragma once

// MAC addresses: the 48-bit link-layer addresses that Ethernet uses to say which
// interface a frame is for and which one sent it. See Kurose and Ross, 8th ed.,
// section 6.4.1.
//
//     const MacAddress host{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
//     is_broadcast(BroadcastMac);   // true
//     is_multicast(host);           // false: the lowest bit of 0x00 is 0
//
// The six bytes are kept in the order they travel on the wire, so writing an
// address into a frame is copying the bytes, with no byte-order question.
// Reading and writing addresses as text (00:00:5e:00:53:01) is issue #10.

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>

namespace netsim {

struct MacAddress {
    std::array<std::uint8_t, 6> bytes{};

    // Compares the bytes in order, like comparing two strings. This gives ==,
    // !=, <, <=, > and >=, so addresses can be keys in a std::map or be sorted,
    // and the order is the same on every machine (ADR-0003).
    friend constexpr auto operator<=>(const MacAddress&, const MacAddress&) = default;
};

// The number of bytes in a MAC address on the wire.
inline constexpr std::size_t MacAddressSize = 6;

// ff:ff:ff:ff:ff:ff, delivered to every interface on the link (ARP requests
// use it).
inline constexpr MacAddress BroadcastMac{{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}};

// True for ff:ff:ff:ff:ff:ff.
[[nodiscard]] constexpr bool is_broadcast(const MacAddress& address) {
    return address == BroadcastMac;
}

// True when the address names a group of interfaces rather than one: the lowest
// bit of the first byte (the I/G bit, "individual/group") is 1. Ethernet sends
// each byte least significant bit first, so this is the very first bit on the
// wire. The broadcast address is a multicast address too.
[[nodiscard]] constexpr bool is_multicast(const MacAddress& address) {
    return (unsigned{address.bytes[0]} & 0x01U) != 0;
}

} // namespace netsim
