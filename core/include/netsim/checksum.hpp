#pragma once

// The Internet checksum (RFC 1071), used by the IPv4 header (RFC 791, 3.1) and
// by ICMP (RFC 792), and verified by Wireshark when it decodes them.
//
// The checksum is the ones' complement of the ones' complement sum of the data
// read as big-endian 16-bit words. To fill a header's checksum field, set the
// field to zero, compute the checksum over the header and store the result
// big-endian:
//
//     header[10] = 0; header[11] = 0;
//     store_u16(header, 10, internet_checksum(header));
//
// To verify received data, compute it over the data with the checksum field as
// received: the result is 0 when the data is intact.
//
// It catches every single-bit error but not every error: swapping two 16-bit
// words, or two errors that cancel out in the sum, leave it unchanged.

#include <cstdint>
#include <span>

namespace netsim {

// Returns the 16-bit value to store in a checksum field. An odd last byte is
// the high byte of a final word whose low byte is zero. Empty data gives
// 0xFFFF.
[[nodiscard]] std::uint16_t internet_checksum(std::span<const std::uint8_t> data);

} // namespace netsim
