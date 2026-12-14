#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/icmp.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

// Where the checksum sits in the message, to fill it in after the rest.
constexpr std::size_t ChecksumOffset = 2;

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

} // namespace netsim
