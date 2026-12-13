#pragma once

// Reading and writing integers in network byte order (big-endian: the most
// significant byte first). See RFC 791, Appendix B, "Data Transmission Order".
//
// The 16-bit value 0x0800 (the EtherType of IPv4) is the two bytes 08 00 on
// the wire, whatever the byte order of the machine running the simulation.
// Every multi-byte field is assembled or split byte by byte with shifts, never
// by copying an integer's memory (ADR-0008).
//
//     std::vector<std::uint8_t> frame;
//     ByteWriter writer{frame};
//     writer.write_u16(0x0800);                 // frame is now {0x08, 0x00}
//
//     ByteReader reader{frame};
//     Result<std::uint16_t> type = reader.read_u16();
//     if (!type) { ... }                        // too few bytes: malformed
//
// A read that needs more bytes than remain fails with an Error and does not
// move the reader, because short input is an expected kind of malformed packet.

#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

// Reads big-endian integers and byte runs from a buffer it does not own. The
// buffer must outlive the reader, and spans returned by read_bytes() point
// into it.
class ByteReader {
  public:
    explicit ByteReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] Result<std::uint8_t> read_u8();
    [[nodiscard]] Result<std::uint16_t> read_u16();
    [[nodiscard]] Result<std::uint32_t> read_u32();

    // The next count bytes, without copying them. count == 0 always succeeds,
    // even at the end of the buffer, and returns an empty span.
    [[nodiscard]] Result<std::span<const std::uint8_t>> read_bytes(std::size_t count);

    // How many bytes have been read so far.
    [[nodiscard]] std::size_t offset() const { return offset_; }

    // How many bytes are left to read.
    [[nodiscard]] std::size_t remaining() const { return bytes_.size() - offset_; }

  private:
    std::span<const std::uint8_t> bytes_;
    std::size_t offset_ = 0;
};

// Appends big-endian integers and byte runs to a vector it does not own. The
// vector must outlive the writer. Writing cannot fail: the vector grows (if
// memory runs out the program stops, ADR-0006).
class ByteWriter {
  public:
    explicit ByteWriter(std::vector<std::uint8_t>& out) : out_(&out) {}

    void write_u8(std::uint8_t value);
    void write_u16(std::uint16_t value);
    void write_u32(std::uint32_t value);
    void write_bytes(std::span<const std::uint8_t> bytes);

    // The size of the vector, which is where the next write goes. Useful to
    // remember the offset of a field that is filled in later (store_u16).
    [[nodiscard]] std::size_t size() const { return out_->size(); }

  private:
    // A pointer rather than a reference, so the writer stays assignable.
    std::vector<std::uint8_t>* out_;
};

// Overwrites the two bytes at offset with value, big-endian. Used to fill in a
// field computed after the rest of the header is written, such as a checksum.
// The offset comes from our own code, so an out-of-range offset is a bug: it
// triggers NETSIM_CORE_ASSERT, and nothing is written.
void store_u16(std::span<std::uint8_t> bytes, std::size_t offset, std::uint16_t value);

} // namespace netsim
