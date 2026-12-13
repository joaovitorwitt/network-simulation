#include <netsim/assert.hpp>
#include <netsim/bytes.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

Error too_short(std::size_t wanted, std::size_t offset, std::size_t remaining) {
    std::string message = "need " + std::to_string(wanted) + " bytes at offset " +
                          std::to_string(offset) + ", but only " + std::to_string(remaining) +
                          " remain";
    return Error{std::move(message)};
}

} // namespace

Result<std::uint8_t> ByteReader::read_u8() {
    if (remaining() < 1) {
        return too_short(1, offset_, remaining());
    }
    const std::uint8_t value = bytes_[offset_];
    offset_ += 1;
    return value;
}

Result<std::uint16_t> ByteReader::read_u16() {
    if (remaining() < 2) {
        return too_short(2, offset_, remaining());
    }
    // The first byte is the most significant. The arithmetic happens in
    // unsigned int (integer promotion), so the result is narrowed explicitly.
    const auto value = static_cast<std::uint16_t>((unsigned{bytes_[offset_]} << 8U) |
                                                  unsigned{bytes_[offset_ + 1]});
    offset_ += 2;
    return value;
}

Result<std::uint32_t> ByteReader::read_u32() {
    if (remaining() < 4) {
        return too_short(4, offset_, remaining());
    }
    // Each byte is widened to 32 bits before shifting: shifting an 8-bit value
    // promoted to int by 24 could overflow into the sign bit.
    const std::uint32_t value =
        (std::uint32_t{bytes_[offset_]} << 24U) | (std::uint32_t{bytes_[offset_ + 1]} << 16U) |
        (std::uint32_t{bytes_[offset_ + 2]} << 8U) | std::uint32_t{bytes_[offset_ + 3]};
    offset_ += 4;
    return value;
}

Result<std::span<const std::uint8_t>> ByteReader::read_bytes(std::size_t count) {
    if (remaining() < count) {
        return too_short(count, offset_, remaining());
    }
    const std::span<const std::uint8_t> run = bytes_.subspan(offset_, count);
    offset_ += count;
    return run;
}

void ByteWriter::write_u8(std::uint8_t value) {
    out_->push_back(value);
}

void ByteWriter::write_u16(std::uint16_t value) {
    // Most significant byte first; the mask keeps only the byte we want.
    // unsigned{value}: on its own, a std::uint16_t is promoted to (signed) int
    // before any arithmetic, and bitwise operations on signed values are
    // easy to get wrong.
    out_->push_back(static_cast<std::uint8_t>((unsigned{value} >> 8U) & 0xFFU));
    out_->push_back(static_cast<std::uint8_t>(unsigned{value} & 0xFFU));
}

void ByteWriter::write_u32(std::uint32_t value) {
    out_->push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
    out_->push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    out_->push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    out_->push_back(static_cast<std::uint8_t>(value & 0xFFU));
}

void ByteWriter::write_bytes(std::span<const std::uint8_t> bytes) {
    out_->insert(out_->end(), bytes.begin(), bytes.end());
}

void store_u16(std::span<std::uint8_t> bytes, std::size_t offset, std::uint16_t value) {
    // Written as "offset <= size - 2" so that a huge offset cannot overflow.
    const bool fits = bytes.size() >= 2 && offset <= bytes.size() - 2;
    NETSIM_CORE_ASSERT(fits, "store_u16 offset out of range");
    if (!fits) {
        return; // assertions may be disabled: still never write out of bounds
    }
    bytes[offset] = static_cast<std::uint8_t>((unsigned{value} >> 8U) & 0xFFU);
    bytes[offset + 1] = static_cast<std::uint8_t>(unsigned{value} & 0xFFU);
}

} // namespace netsim
