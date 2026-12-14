#pragma once

// IPv4 addresses and prefixes. See Kurose and Ross, 8th ed., section 4.3.2.
//
// An address is 32 bits. People write it as four decimal bytes, 192.0.2.1,
// which is the number 0xC0000201. Here it is kept as that number, in the
// machine's own byte order ("host order"), so comparing, masking and counting
// are plain integer operations. Byte order only matters on the wire, where
// ByteWriter::write_u32 and ByteReader::read_u32 put the most significant byte
// (192) first.
//
//     const Ipv4Address host = make_ipv4_address(192, 0, 2, 77);   // 0xC000024D
//     const Ipv4Prefix subnet{host, 24};                            // 192.0.2.77/24
//     network_address(subnet);     // 192.0.2.0
//     broadcast_address(subnet);   // 192.0.2.255
//     contains(subnet, make_ipv4_address(192, 0, 3, 1));            // false
//
// As text, the same values are "192.0.2.77" and "192.0.2.77/24" (to_string,
// parse_ipv4_address and parse_ipv4_prefix, at the end of this file).

#include <netsim/result.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace netsim {

struct Ipv4Address {
    // Host order: 192.0.2.1 is 0xC0000201.
    std::uint32_t value = 0;

    // Compares the numbers, so 10.0.0.1 < 192.0.2.1, on every machine.
    friend constexpr auto operator<=>(const Ipv4Address&, const Ipv4Address&) = default;
};

// The number of bytes in an IPv4 address on the wire.
inline constexpr std::size_t Ipv4AddressSize = 4;

// The address a.b.c.d, such as make_ipv4_address(192, 0, 2, 1).
[[nodiscard]] constexpr Ipv4Address make_ipv4_address(std::uint8_t a, std::uint8_t b,
                                                      std::uint8_t c, std::uint8_t d) {
    // std::uint32_t{...} first: an std::uint8_t would be promoted to int, and
    // shifting 192 left by 24 does not fit in a signed 32-bit int.
    const std::uint32_t value = (std::uint32_t{a} << 24U) | (std::uint32_t{b} << 16U) |
                                (std::uint32_t{c} << 8U) | std::uint32_t{d};
    return Ipv4Address{value};
}

// An address together with a prefix length, as in 192.0.2.77/24: the first
// `length` bits name the network, the rest name the host inside it. The address
// is kept as given (an interface's own address, not only the network), and
// length goes from 0 (every address) to 32 (one address). A length above 32 is
// a bug in the caller; the functions below assert on it.
struct Ipv4Prefix {
    Ipv4Address address;
    std::uint8_t length = 0;

    friend constexpr bool operator==(const Ipv4Prefix&, const Ipv4Prefix&) = default;
};

inline constexpr std::uint8_t Ipv4MaxPrefixLength = 32;

// The subnet mask: `length` one bits followed by zeros. /24 is 255.255.255.0.
[[nodiscard]] Ipv4Address mask(const Ipv4Prefix& prefix);

// The address with the host bits cleared: 192.0.2.77/24 gives 192.0.2.0.
[[nodiscard]] Ipv4Address network_address(const Ipv4Prefix& prefix);

// The address with the host bits set: 192.0.2.77/24 gives 192.0.2.255.
[[nodiscard]] Ipv4Address broadcast_address(const Ipv4Prefix& prefix);

// True when the network bits of address are those of the prefix.
[[nodiscard]] bool contains(const Ipv4Prefix& prefix, Ipv4Address address);

// --- Text form (RFC 4632, section 3.1) ---------------------------------------

// The address in dotted decimal, such as "192.0.2.1".
[[nodiscard]] std::string to_string(Ipv4Address address);

// The address, '/' and the length, such as "192.0.2.77/24". The address is
// printed as stored, host bits included.
[[nodiscard]] std::string to_string(const Ipv4Prefix& prefix);

// Reads exactly four decimal numbers from 0 to 255 separated by dots, such as
// "192.0.2.1". A number with a leading zero ("010") is refused: some programs
// read it as octal (8), others as decimal (10), so it is ambiguous. Signs,
// spaces and anything else are refused too; the Error message says what is
// wrong.
[[nodiscard]] Result<Ipv4Address> parse_ipv4_address(std::string_view text);

// Reads an address, '/' and a length from 0 to 32, such as "192.168.1.10/24".
// The address is kept as typed: it does not become 192.168.1.0/24, because an
// interface needs both its own address and the length of its network.
[[nodiscard]] Result<Ipv4Prefix> parse_ipv4_prefix(std::string_view text);

} // namespace netsim
