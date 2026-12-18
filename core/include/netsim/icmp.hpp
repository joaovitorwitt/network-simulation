#pragma once

// ICMP messages (RFC 792), carried in IPv4 packets with protocol 1: echo request
// and echo reply, the messages behind ping, and the two error messages a router
// or a host sends when it cannot deliver a packet, destination unreachable and
// time exceeded. See Kurose and Ross, 8th ed., section 5.6 "ICMP: The Internet
// Control Message Protocol".
//
// Every ICMP message starts with the same 8-byte header; what its last 4 bytes
// mean depends on the type:
//
//     offset  size  field
//          0     1  type: 8 echo request, 0 echo reply, 3 destination unreachable, ...
//          1     1  code: a subtype; 0 for echo
//          2     2  checksum: Internet checksum over the whole message, data included
//          4     4  rest of header; for echo: identifier (2 bytes), sequence number (2)
//          8     -  data; for echo: anything, which the reply copies back
//
// ICMP rides inside IP, like TCP and UDP, but it is part of the network layer:
// it reports on IP itself (errors, reachability) instead of carrying data for
// applications. The checksum covers only the ICMP message, not the IP header.
//
// Reading is split in two:
//
//     parse_icmp_message()  the common part: type, code, checksum; any type
//     parse_icmp_echo()     the echo fields of a message of type 0 or 8
//     parse_icmp_error()    the quoted packet of a message of type 3 or 11
//
// An error message tells the sender of a packet why it was not delivered, and
// quotes the start of that packet, from its IP header on, so the sender can
// tell which packet it was (RFC 792; RFC 1812, 4.3.2.3):
//
//     offset  size  field
//          0     1  type: 3 destination unreachable, 11 time exceeded
//          1     1  code: why; for type 3, 0 network, 1 host, 2 protocol unreachable
//          2     2  checksum
//          4     4  unused: zero
//          8     -  the packet as it was received, IP header first, cut so that
//                   the whole error is at most 576 bytes: 548 bytes of quote
//
// RFC 792 asks only for the IP header and 8 bytes of data (enough for the
// ports of TCP and UDP, or the identifier and sequence of an echo); Linux
// quotes up to 576 bytes, as RFC 1812 recommends, and so does build_icmp_error.
// read_quoted_packet() reads the quoted header, and, when the quoted packet is
// an echo, its identifier and sequence: what ping needs to match an error to
// one of its requests.
//
// An unknown type is not corruption: parse_icmp_message() accepts it and gives
// its type and code, so a host can ignore it and the inspector can name it.
//
// Writing and reading an echo request:
//
//     IcmpEcho echo;
//     echo.identifier = 0x1234;
//     echo.sequence = 1;
//     echo.data = payload;
//     std::vector<std::uint8_t> bytes = build_icmp_echo(echo);
//
//     Result<IcmpMessage> message = parse_icmp_message(bytes);
//     Result<IcmpEcho> received = parse_icmp_echo(message.value());

#include <netsim/ipv4.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace netsim {

// Type, code, checksum and the 4 bytes that depend on the type.
inline constexpr std::size_t IcmpHeaderSize = 8;

// Values of the type field (IANA "ICMP Type Numbers").
inline constexpr std::uint8_t IcmpTypeEchoReply = 0;
inline constexpr std::uint8_t IcmpTypeDestinationUnreachable = 3;
inline constexpr std::uint8_t IcmpTypeEchoRequest = 8;
inline constexpr std::uint8_t IcmpTypeTimeExceeded = 11;

// Codes of destination unreachable (RFC 792; RFC 1812, 5.2.7.1).
inline constexpr std::uint8_t IcmpCodeNetworkUnreachable = 0;  // no route
inline constexpr std::uint8_t IcmpCodeHostUnreachable = 1;     // the next hop did not answer ARP
inline constexpr std::uint8_t IcmpCodeProtocolUnreachable = 2; // no such protocol here
inline constexpr std::uint8_t IcmpCodePortUnreachable = 3;     // UDP: no program on the port

// Codes of time exceeded.
inline constexpr std::uint8_t IcmpCodeTtlExceeded = 0; // "time to live exceeded in transit"

// An error message is at most this big, IP header included: the 576 bytes every
// host must accept (RFC 791). Linux caps its errors there (icmp_send).
inline constexpr std::size_t IcmpErrorMaxPacketSize = 576;
// So the quote is at most 576 - 20 (IP header) - 8 (ICMP header) = 548 bytes.
inline constexpr std::size_t IcmpErrorMaxQuote =
    IcmpErrorMaxPacketSize - Ipv4HeaderSize - IcmpHeaderSize;

// The common part of any ICMP message, as received.
struct IcmpMessage {
    std::uint8_t type = 0;
    std::uint8_t code = 0;
    std::uint16_t checksum = 0; // as received; parse_icmp_message() has checked it
    // Bytes 4 to 7, read big-endian. Their meaning depends on the type.
    std::uint32_t rest_of_header = 0;
    // The bytes after the 8-byte header. Points into the parsed buffer, which
    // must outlive it.
    std::span<const std::uint8_t> data;
};

// An echo request or echo reply (RFC 792, "Echo or Echo Reply Message").
//
// The identifier and sequence number let the sender match replies to requests:
// ping uses one identifier per run and counts the sequence up from 1. The
// receiver of a request answers with a reply that copies the identifier,
// sequence number and data (RFC 1122, section 3.2.2.6).
struct IcmpEcho {
    bool is_reply = false; // type 0 when true, type 8 when false
    std::uint16_t identifier = 0;
    std::uint16_t sequence = 0;
    // Points into a buffer that must outlive it.
    std::span<const std::uint8_t> data;
};

// A destination unreachable or time exceeded message (RFC 792).
struct IcmpError {
    std::uint8_t type = IcmpTypeDestinationUnreachable;
    std::uint8_t code = IcmpCodeNetworkUnreachable;
    // The start of the packet the error is about, from its IP header: as given
    // to build_icmp_error (which quotes at most 548 bytes of it), or as
    // received. Points into a buffer that must outlive it.
    std::span<const std::uint8_t> quoted;
};

// The echo request or reply a quoted packet carried: enough for ping to know
// which of its requests an error is about.
struct QuotedEcho {
    bool is_reply = false;
    std::uint16_t identifier = 0;
    std::uint16_t sequence = 0;
    friend constexpr bool operator==(const QuotedEcho&, const QuotedEcho&) = default;
};

// What can be read of a quoted packet. Its checksums are not checked, since
// the quote is usually not the whole packet.
struct QuotedPacket {
    ReceivedIpv4Header header;
    // When the quoted packet is an ICMP echo, not a fragment after the first,
    // with its first 8 bytes quoted.
    std::optional<QuotedEcho> echo;
};

// The message: type 8 or 0, code 0, checksum, identifier, sequence, data. It
// does not fail; the size limit comes from the IPv4 packet that carries it.
[[nodiscard]] std::vector<std::uint8_t> build_icmp_echo(const IcmpEcho& echo);

// The message: type, code, checksum, 4 zero bytes, then the first 548 bytes of
// error.quoted (all of it when it is shorter). It does not fail.
[[nodiscard]] std::vector<std::uint8_t> build_icmp_error(const IcmpError& error);

// The common header of any message. Fails when there are fewer than 8 bytes or
// the checksum over all the bytes is wrong. bytes must be the whole message
// (the IPv4 payload), because the checksum covers all of it.
[[nodiscard]] Result<IcmpMessage> parse_icmp_message(std::span<const std::uint8_t> bytes);

// The echo fields of a message of type 0 or 8. Fails for any other type. The
// code is not checked: RFC 792 says it is 0, and Linux answers whatever it is.
[[nodiscard]] Result<IcmpEcho> parse_icmp_echo(const IcmpMessage& message);

// The type, code and quote of a message of type 3 or 11. Fails for any other
// type. The 4 unused bytes are not checked: RFC 4884 has since given some of
// them a meaning, and receivers ignore them.
[[nodiscard]] Result<IcmpError> parse_icmp_error(const IcmpMessage& message);

// The quoted IP header, and the echo it carried, if any. Fails when the quote
// is shorter than 20 bytes, its version is not 4 or its header length is less
// than 5 words or longer than the quote.
[[nodiscard]] Result<QuotedPacket> read_quoted_packet(std::span<const std::uint8_t> quoted);

// Whether a message of this type is an error, which never gets an error back
// (RFC 1122, 3.2.2). As in Linux's icmp_pointers table: every type but the
// queries and their answers (echo 0 and 8, timestamp 13 and 14, information
// 15 and 16, address mask 17 and 18), and every type above 18.
[[nodiscard]] bool is_icmp_error_type(std::uint8_t type);

} // namespace netsim
