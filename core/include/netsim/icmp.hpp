#pragma once

// ICMP messages (RFC 792), carried in IPv4 packets with protocol 1. For now only
// echo request and echo reply, the messages behind ping. See Kurose and Ross,
// 8th ed., section 5.6 "ICMP: The Internet Control Message Protocol".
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
// Reading is split in two, so that M4 can add the error messages (destination
// unreachable, time exceeded) next to echo:
//
//     parse_icmp_message()  the common part: type, code, checksum; any type
//     parse_icmp_echo()     the echo fields of a message of type 0 or 8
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

#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

// Type, code, checksum and the 4 bytes that depend on the type.
inline constexpr std::size_t IcmpHeaderSize = 8;

// Values of the type field (IANA "ICMP Type Numbers").
inline constexpr std::uint8_t IcmpTypeEchoReply = 0;
inline constexpr std::uint8_t IcmpTypeEchoRequest = 8;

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

// The message: type 8 or 0, code 0, checksum, identifier, sequence, data. It
// does not fail; the size limit comes from the IPv4 packet that carries it.
[[nodiscard]] std::vector<std::uint8_t> build_icmp_echo(const IcmpEcho& echo);

// The common header of any message. Fails when there are fewer than 8 bytes or
// the checksum over all the bytes is wrong. bytes must be the whole message
// (the IPv4 payload), because the checksum covers all of it.
[[nodiscard]] Result<IcmpMessage> parse_icmp_message(std::span<const std::uint8_t> bytes);

// The echo fields of a message of type 0 or 8. Fails for any other type. The
// code is not checked: RFC 792 says it is 0, and Linux answers whatever it is.
[[nodiscard]] Result<IcmpEcho> parse_icmp_echo(const IcmpMessage& message);

} // namespace netsim
