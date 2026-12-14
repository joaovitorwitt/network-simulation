#include <netsim/checksum.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace netsim {

std::uint16_t internet_checksum(std::span<const std::uint8_t> data) {
    // Ones' complement addition: a carry out of bit 15 wraps around and is
    // added back into bit 0. We add into 32 bits and fold the carries at the
    // end (RFC 1071, 1(2), "deferred carries"). Each word is at most 0xFFFF,
    // so 32 bits hold 65537 words (128 KiB) before overflowing, far more than
    // any packet the simulation handles (IPv4 packets stop at 64 KiB).
    std::uint32_t sum = 0;

    std::size_t i = 0;
    for (; i + 1 < data.size(); i += 2) {
        // std::uint32_t{...} keeps the shift unsigned: uint8_t alone would be
        // promoted to int.
        sum += (std::uint32_t{data[i]} << 8U) | std::uint32_t{data[i + 1]};
    }
    if (i < data.size()) {
        // Odd length: pad the last byte with a zero low byte.
        sum += std::uint32_t{data[i]} << 8U;
    }

    // Fold the carries (the bits above 16) back in. One fold can produce a new
    // carry (0xFFFF + 0x1 = 0x10000), so repeat until none is left.
    while ((sum >> 16U) != 0U) {
        sum = (sum & 0xFFFFU) + (sum >> 16U);
    }

    // ~ inverts every bit of the 32-bit sum; the cast keeps the low 16 bits.
    return static_cast<std::uint16_t>(~sum);
}

} // namespace netsim
