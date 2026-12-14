#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

// Where the checksum sits in the header, to fill it in after the rest.
constexpr std::size_t ChecksumOffset = 10;

// Bits of the 16-bit word at offset 6: three flags, then the fragment offset.
constexpr unsigned ReservedFlagBit = 0x8000U;
constexpr unsigned DontFragmentBit = 0x4000U;
constexpr unsigned MoreFragmentsBit = 0x2000U;
constexpr unsigned FragmentOffsetMask = 0x1FFFU;

Error fail(const std::string& reason) {
    return Error{"invalid IPv4 packet: " + reason};
}

} // namespace

Result<std::vector<std::uint8_t>> build_ipv4_packet(const Ipv4Header& header,
                                                    std::span<const std::uint8_t> payload) {
    const std::size_t total_length = Ipv4HeaderSize + payload.size();
    if (total_length > Ipv4MaxPacketSize) {
        std::string message =
            "IPv4 packet of " + std::to_string(total_length) + " bytes is larger than 1500";
        return Error{std::move(message)};
    }
    if (header.fragment_offset > Ipv4MaxFragmentOffset) {
        std::string message = "IPv4 fragment offset " + std::to_string(header.fragment_offset) +
                              " does not fit in 13 bits";
        return Error{std::move(message)};
    }

    // Version in the high 4 bits, header length (in words) in the low 4.
    const unsigned version_and_length = (unsigned{Ipv4Version} << 4U) | Ipv4MinHeaderLength;

    unsigned flags_and_offset = header.fragment_offset;
    if (header.dont_fragment) {
        flags_and_offset |= DontFragmentBit;
    }
    if (header.more_fragments) {
        flags_and_offset |= MoreFragmentsBit;
    }

    std::vector<std::uint8_t> bytes;
    bytes.reserve(total_length);
    ByteWriter writer{bytes};
    writer.write_u8(static_cast<std::uint8_t>(version_and_length));
    writer.write_u8(header.dscp_ecn);
    writer.write_u16(static_cast<std::uint16_t>(total_length)); // at most 1500: fits
    writer.write_u16(header.identification);
    writer.write_u16(static_cast<std::uint16_t>(flags_and_offset));
    writer.write_u8(header.ttl);
    writer.write_u8(header.protocol);
    writer.write_u16(0); // checksum, filled in below
    writer.write_u32(header.source.value);
    writer.write_u32(header.destination.value);

    // The checksum covers the header only, with its own field taken as zero.
    const std::uint16_t checksum =
        internet_checksum(std::span<const std::uint8_t>{bytes}.first(Ipv4HeaderSize));
    store_u16(bytes, ChecksumOffset, checksum);

    writer.write_bytes(payload);
    return bytes;
}

Result<ReceivedIpv4Header> read_ipv4_header(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < Ipv4HeaderSize) {
        return fail(std::to_string(bytes.size()) + " bytes is shorter than a 20-byte header");
    }

    ByteReader reader{bytes};
    Result<std::uint8_t> version_and_length = reader.read_u8();
    Result<std::uint8_t> dscp_ecn = reader.read_u8();
    Result<std::uint16_t> total_length = reader.read_u16();
    Result<std::uint16_t> identification = reader.read_u16();
    Result<std::uint16_t> flags_and_offset = reader.read_u16();
    Result<std::uint8_t> ttl = reader.read_u8();
    Result<std::uint8_t> protocol = reader.read_u8();
    Result<std::uint16_t> checksum = reader.read_u16();
    Result<std::uint32_t> source = reader.read_u32();
    Result<std::uint32_t> destination = reader.read_u32();
    // The size was checked above, so these reads cannot fail; their Results
    // must still be checked before value() is read.
    if (!version_and_length || !dscp_ecn || !total_length || !identification || !flags_and_offset ||
        !ttl || !protocol || !checksum || !source || !destination) {
        return fail("header could not be read");
    }

    const unsigned first = version_and_length.value();
    const unsigned flags = flags_and_offset.value();

    ReceivedIpv4Header received;
    received.version = static_cast<std::uint8_t>(first >> 4U);
    received.header_length = static_cast<std::uint8_t>(first & 0x0FU);
    received.total_length = total_length.value();
    received.checksum = checksum.value();
    received.reserved_flag = (flags & ReservedFlagBit) != 0;

    Ipv4Header& header = received.header;
    header.dscp_ecn = dscp_ecn.value();
    header.identification = identification.value();
    header.dont_fragment = (flags & DontFragmentBit) != 0;
    header.more_fragments = (flags & MoreFragmentsBit) != 0;
    header.fragment_offset = static_cast<std::uint16_t>(flags & FragmentOffsetMask);
    header.ttl = ttl.value();
    header.protocol = protocol.value();
    header.source = Ipv4Address{source.value()};
    header.destination = Ipv4Address{destination.value()};
    return received;
}

Result<void> validate_ipv4_header(const ReceivedIpv4Header& header,
                                  std::span<const std::uint8_t> bytes) {
    if (header.header_length < Ipv4MinHeaderLength) {
        return fail("header length " + std::to_string(header.header_length) +
                    " is less than 5 words");
    }
    const std::size_t header_bytes = std::size_t{header.header_length} * 4U;
    if (header_bytes > bytes.size()) {
        return fail("header of " + std::to_string(header_bytes) + " bytes is longer than the " +
                    std::to_string(bytes.size()) + " bytes received");
    }
    // Summed with the received checksum in place, an intact header gives 0.
    if (internet_checksum(bytes.first(header_bytes)) != 0) {
        return fail("header checksum is wrong");
    }
    if (header.version != Ipv4Version) {
        return fail("version is " + std::to_string(header.version) + ", expected 4");
    }
    if (header.total_length < header_bytes) {
        return fail("total length " + std::to_string(header.total_length) +
                    " is less than the header length");
    }
    if (header.total_length > bytes.size()) {
        return fail("total length " + std::to_string(header.total_length) + " is more than the " +
                    std::to_string(bytes.size()) + " bytes received");
    }
    return ok();
}

Result<Ipv4Packet> parse_ipv4_packet(std::span<const std::uint8_t> bytes) {
    Result<ReceivedIpv4Header> received = read_ipv4_header(bytes);
    if (!received) {
        return received.error();
    }
    const Result<void> valid = validate_ipv4_header(received.value(), bytes);
    if (!valid) {
        return valid.error();
    }

    // Validation guarantees header_bytes <= total_length <= bytes.size().
    const std::size_t header_bytes = std::size_t{received.value().header_length} * 4U;
    const std::size_t total_length = received.value().total_length;

    Ipv4Packet packet;
    packet.received = received.value();
    packet.payload = bytes.subspan(header_bytes, total_length - header_bytes);
    return packet;
}

} // namespace netsim
