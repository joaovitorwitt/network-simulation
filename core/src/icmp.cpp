#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/result.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

// Where the checksum sits in the message, to fill it in after the rest.
constexpr std::size_t ChecksumOffset = 2;

// The big-endian 16-bit number at offset; the caller has checked the size.
std::uint16_t u16_at(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return static_cast<std::uint16_t>((unsigned{bytes[offset]} << 8U) | bytes[offset + 1]);
}

Error fail(const std::string& reason) {
    return Error{"invalid ICMP message: " + reason};
}

} // namespace

std::vector<std::uint8_t> build_icmp_echo(const IcmpEcho& echo) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(IcmpHeaderSize + echo.data.size());
    ByteWriter writer{bytes};
    writer.write_u8(echo.is_reply ? IcmpTypeEchoReply : IcmpTypeEchoRequest);
    writer.write_u8(0);  // code
    writer.write_u16(0); // checksum, filled in below
    writer.write_u16(echo.identifier);
    writer.write_u16(echo.sequence);
    writer.write_bytes(echo.data);

    // Unlike the IPv4 header checksum, this one covers the data too.
    store_u16(bytes, ChecksumOffset, internet_checksum(bytes));
    return bytes;
}

std::vector<std::uint8_t> build_icmp_error(const IcmpError& error) {
    const std::span<const std::uint8_t> quoted =
        error.quoted.first(std::min(error.quoted.size(), IcmpErrorMaxQuote));
    std::vector<std::uint8_t> bytes;
    bytes.reserve(IcmpHeaderSize + quoted.size());
    ByteWriter writer{bytes};
    writer.write_u8(error.type);
    writer.write_u8(error.code);
    writer.write_u16(0); // checksum, filled in below
    writer.write_u32(0); // unused
    writer.write_bytes(quoted);
    store_u16(bytes, ChecksumOffset, internet_checksum(bytes));
    return bytes;
}

Result<IcmpMessage> parse_icmp_message(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < IcmpHeaderSize) {
        return fail(std::to_string(bytes.size()) + " bytes is shorter than an 8-byte header");
    }
    // Summed with the received checksum in place, an intact message gives 0.
    if (internet_checksum(bytes) != 0) {
        return fail("checksum is wrong");
    }

    ByteReader reader{bytes};
    Result<std::uint8_t> type = reader.read_u8();
    Result<std::uint8_t> code = reader.read_u8();
    Result<std::uint16_t> checksum = reader.read_u16();
    Result<std::uint32_t> rest_of_header = reader.read_u32();
    // The size was checked above, so these reads cannot fail; their Results
    // must still be checked before value() is read.
    if (!type || !code || !checksum || !rest_of_header) {
        return fail("header could not be read");
    }

    IcmpMessage message;
    message.type = type.value();
    message.code = code.value();
    message.checksum = checksum.value();
    message.rest_of_header = rest_of_header.value();
    message.data = bytes.subspan(IcmpHeaderSize);
    return message;
}

Result<IcmpEcho> parse_icmp_echo(const IcmpMessage& message) {
    if (message.type != IcmpTypeEchoRequest && message.type != IcmpTypeEchoReply) {
        std::string text = "ICMP message of type " + std::to_string(message.type) + " code " +
                           std::to_string(message.code) + " is not an echo request or reply";
        return Error{std::move(text)};
    }

    // Identifier in the high 16 bits of the rest of header, sequence in the low.
    const std::uint32_t rest = message.rest_of_header;

    IcmpEcho echo;
    echo.is_reply = message.type == IcmpTypeEchoReply;
    echo.identifier = static_cast<std::uint16_t>(rest >> 16U);
    echo.sequence = static_cast<std::uint16_t>(rest & 0xFFFFU);
    echo.data = message.data;
    return echo;
}

Result<IcmpError> parse_icmp_error(const IcmpMessage& message) {
    if (message.type != IcmpTypeDestinationUnreachable && message.type != IcmpTypeTimeExceeded) {
        std::string text = "ICMP message of type " + std::to_string(message.type) + " code " +
                           std::to_string(message.code) +
                           " is not a destination unreachable or time exceeded";
        return Error{std::move(text)};
    }
    IcmpError error;
    error.type = message.type;
    error.code = message.code;
    error.quoted = message.data;
    return error;
}

Result<QuotedPacket> read_quoted_packet(std::span<const std::uint8_t> quoted) {
    Result<ReceivedIpv4Header> header = read_ipv4_header(quoted);
    if (!header) {
        return Error{"quoted packet: " + header.error().message};
    }
    const ReceivedIpv4Header& received = header.value();
    if (received.version != Ipv4Version) {
        std::string message =
            "quoted packet: version is " + std::to_string(received.version) + ", expected 4";
        return Error{std::move(message)};
    }
    const std::size_t header_bytes = std::size_t{received.header_length} * 4U;
    if (received.header_length < Ipv4MinHeaderLength || header_bytes > quoted.size()) {
        std::string message =
            "quoted packet: header length " + std::to_string(received.header_length) +
            " words does not fit in the " + std::to_string(quoted.size()) + " bytes quoted";
        return Error{std::move(message)};
    }

    QuotedPacket packet;
    packet.header = received;
    // The echo fields are the first 8 bytes after the header. A fragment after
    // the first carries the middle of a message, not its header.
    const std::span<const std::uint8_t> payload = quoted.subspan(header_bytes);
    if (received.header.protocol == Ipv4ProtocolIcmp && received.header.fragment_offset == 0 &&
        payload.size() >= IcmpHeaderSize &&
        (payload[0] == IcmpTypeEchoRequest || payload[0] == IcmpTypeEchoReply)) {
        QuotedEcho echo;
        echo.is_reply = payload[0] == IcmpTypeEchoReply;
        echo.identifier = u16_at(payload, 4);
        echo.sequence = u16_at(payload, 6);
        packet.echo = echo;
    }
    return packet;
}

bool is_icmp_error_type(std::uint8_t type) {
    constexpr std::uint8_t TimestampRequest = 13;
    constexpr std::uint8_t LastQueryType = 18; // address mask reply
    if (type > LastQueryType) {
        return true;
    }
    return type != IcmpTypeEchoReply && type != IcmpTypeEchoRequest && type < TimestampRequest;
}

} // namespace netsim
