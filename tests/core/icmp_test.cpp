#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

using netsim::build_icmp_echo;
using netsim::build_icmp_error;
using netsim::IcmpEcho;
using netsim::IcmpError;
using netsim::IcmpMessage;
using netsim::parse_icmp_echo;
using netsim::parse_icmp_error;
using netsim::parse_icmp_message;
using netsim::Result;

namespace {

// 00 01 02 ... : the data Linux ping puts after its timestamp, here without it.
std::vector<std::uint8_t> data_of(std::size_t size) {
    std::vector<std::uint8_t> data(size);
    for (std::size_t i = 0; i < size; ++i) {
        data[i] = static_cast<std::uint8_t>(i);
    }
    return data;
}

// The request of the issue: identifier 0x1234, sequence 1.
IcmpEcho example_echo(std::span<const std::uint8_t> data) {
    IcmpEcho echo;
    echo.identifier = 0x1234;
    echo.sequence = 1;
    echo.data = data;
    return echo;
}

bool starts_with(const std::vector<std::uint8_t>& bytes, std::span<const std::uint8_t> prefix) {
    return bytes.size() >= prefix.size() &&
           std::ranges::equal(prefix, std::span<const std::uint8_t>{bytes}.first(prefix.size()));
}

// Builds the echo, parses it back and checks every field survived.
bool round_trips(const IcmpEcho& echo) {
    const std::vector<std::uint8_t> bytes = build_icmp_echo(echo);
    const Result<IcmpMessage> message = parse_icmp_message(bytes);
    if (!message) {
        return false;
    }
    const Result<IcmpEcho> parsed = parse_icmp_echo(message.value());
    if (!parsed) {
        return false;
    }
    return parsed.value().is_reply == echo.is_reply &&
           parsed.value().identifier == echo.identifier &&
           parsed.value().sequence == echo.sequence &&
           std::ranges::equal(parsed.value().data, echo.data);
}

} // namespace

TEST_CASE("an echo request is written as Wireshark shows it", "[icmp]") {
    const std::vector<std::uint8_t> data = data_of(56);
    const std::vector<std::uint8_t> bytes = build_icmp_echo(example_echo(data));

    // clang-format off
    constexpr std::array<std::uint8_t, 8> Header{
        0x08,       // type 8, echo request
        0x00,       // code 0
        0xee, 0xb7, // checksum
        0x12, 0x34, // identifier
        0x00, 0x01, // sequence number
    };
    // clang-format on
    REQUIRE(bytes.size() == 64);
    REQUIRE(starts_with(bytes, Header));
    REQUIRE(std::ranges::equal(std::span<const std::uint8_t>{bytes}.subspan(8), data));
}

TEST_CASE("the matching echo reply differs only in type and checksum", "[icmp]") {
    const std::vector<std::uint8_t> data = data_of(56);
    IcmpEcho reply = example_echo(data);
    reply.is_reply = true;
    const std::vector<std::uint8_t> bytes = build_icmp_echo(reply);

    // clang-format off
    constexpr std::array<std::uint8_t, 8> Header{
        0x00,       // type 0, echo reply
        0x00,       // code 0
        0xf6, 0xb7, // checksum: 0xeeb7 + 0x0800, since the type went down by 8
        0x12, 0x34, // identifier
        0x00, 0x01, // sequence number
    };
    // clang-format on
    REQUIRE(bytes.size() == 64);
    REQUIRE(starts_with(bytes, Header));
}

TEST_CASE("a parsed echo request gives back its fields", "[icmp]") {
    const std::vector<std::uint8_t> data = data_of(56);
    const std::vector<std::uint8_t> bytes = build_icmp_echo(example_echo(data));

    const Result<IcmpMessage> message = parse_icmp_message(bytes);
    REQUIRE(message);
    REQUIRE(message.value().type == netsim::IcmpTypeEchoRequest);
    REQUIRE(message.value().code == 0);
    REQUIRE(message.value().checksum == 0xeeb7);
    REQUIRE(message.value().rest_of_header == 0x12340001U);
    REQUIRE(message.value().data.size() == 56);

    const Result<IcmpEcho> echo = parse_icmp_echo(message.value());
    REQUIRE(echo);
    REQUIRE(!echo.value().is_reply);
    REQUIRE(echo.value().identifier == 0x1234);
    REQUIRE(echo.value().sequence == 1);
    // The data points into the parsed bytes, not into a copy.
    REQUIRE(echo.value().data.data() == bytes.data() + 8);
}

TEST_CASE("echo messages with odd-length and empty data convert back and forth", "[icmp]") {
    const std::vector<std::uint8_t> odd = data_of(57);
    REQUIRE(round_trips(example_echo(odd)));

    IcmpEcho reply = example_echo(odd);
    reply.is_reply = true;
    reply.identifier = 0xffff;
    reply.sequence = 0xfffe;
    REQUIRE(round_trips(reply));

    const IcmpEcho empty = example_echo({});
    REQUIRE(build_icmp_echo(empty).size() == 8);
    REQUIRE(round_trips(empty));
}

TEST_CASE("an ICMP message shorter than 8 bytes is rejected", "[icmp]") {
    const std::vector<std::uint8_t> bytes = build_icmp_echo(example_echo({}));
    REQUIRE(!parse_icmp_message(std::span<const std::uint8_t>{bytes}.first(7)));
    REQUIRE(!parse_icmp_message({}));
}

TEST_CASE("one flipped data bit is caught by the checksum", "[icmp]") {
    const std::vector<std::uint8_t> data = data_of(56);
    std::vector<std::uint8_t> bytes = build_icmp_echo(example_echo(data));
    bytes[40] ^= 0x10U;

    const Result<IcmpMessage> message = parse_icmp_message(bytes);
    REQUIRE(!message);
    REQUIRE(message.error().message == "invalid ICMP message: checksum is wrong");
}

TEST_CASE("an unknown type is reported with its type and code, not as corruption", "[icmp]") {
    // A timestamp request (type 13), which this simulator does not implement.
    std::vector<std::uint8_t> bytes = build_icmp_echo(example_echo({}));
    bytes[0] = 13;
    netsim::store_u16(bytes, 2, 0);
    netsim::store_u16(bytes, 2, netsim::internet_checksum(bytes));

    const Result<IcmpMessage> message = parse_icmp_message(bytes);
    REQUIRE(message);
    REQUIRE(message.value().type == 13);
    REQUIRE(message.value().code == 0);

    const Result<IcmpEcho> echo = parse_icmp_echo(message.value());
    REQUIRE(!echo);
    REQUIRE(echo.error().message ==
            "ICMP message of type 13 code 0 is not an echo request or reply");
}

// --- Error messages ------------------------------------------------------------------

namespace {

// An IPv4 packet carrying an echo request of `data_size` bytes, from
// 192.0.2.1 to 198.51.100.1 with TTL 1: 28 + data_size bytes.
std::vector<std::uint8_t> echo_packet(std::size_t data_size) {
    const std::vector<std::uint8_t> data = data_of(data_size);
    const std::vector<std::uint8_t> icmp = build_icmp_echo(example_echo(data));
    netsim::Ipv4Header header;
    header.identification = 0x0102;
    header.ttl = 1;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = netsim::make_ipv4_address(192, 0, 2, 1);
    header.destination = netsim::make_ipv4_address(198, 51, 100, 1);
    Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(header, icmp);
    REQUIRE(packet);
    return std::move(packet.value());
}

IcmpError time_exceeded(std::span<const std::uint8_t> quoted) {
    IcmpError error;
    error.type = netsim::IcmpTypeTimeExceeded;
    error.code = netsim::IcmpCodeTtlExceeded;
    error.quoted = quoted;
    return error;
}

} // namespace

TEST_CASE("a time exceeded is written as Wireshark shows it", "[icmp]") {
    const std::vector<std::uint8_t> original = echo_packet(56);
    REQUIRE(original.size() == 84);
    const std::vector<std::uint8_t> bytes = build_icmp_error(time_exceeded(original));

    // Type 11, code 0, a checksum, 4 unused zero bytes, then the whole ping.
    REQUIRE(bytes.size() == 8 + 84);
    CHECK(bytes[0] == 11);
    CHECK(bytes[1] == 0);
    CHECK(netsim::internet_checksum(bytes) == 0);
    CHECK(bytes[4] == 0);
    CHECK(bytes[5] == 0);
    CHECK(bytes[6] == 0);
    CHECK(bytes[7] == 0);
    CHECK(std::ranges::equal(std::span{bytes}.subspan(8), original));
}

TEST_CASE("an error quotes at most 548 bytes, for 576 in all", "[icmp]") {
    // 1500 bytes: the largest packet. Its error is 556 bytes of ICMP, which
    // with a 20-byte IP header make the 576 of RFC 1812.
    const std::vector<std::uint8_t> original = echo_packet(1500 - 28);
    REQUIRE(original.size() == 1500);
    IcmpError unreachable;
    unreachable.type = netsim::IcmpTypeDestinationUnreachable;
    unreachable.code = netsim::IcmpCodeHostUnreachable;
    unreachable.quoted = original;
    const std::vector<std::uint8_t> bytes = build_icmp_error(unreachable);
    REQUIRE(bytes.size() == 556);
    CHECK(netsim::IcmpErrorMaxQuote == 548);
    CHECK(std::ranges::equal(std::span{bytes}.subspan(8), std::span{original}.first(548)));

    const Result<IcmpMessage> message = parse_icmp_message(bytes);
    REQUIRE(message);
    const Result<IcmpError> parsed = parse_icmp_error(message.value());
    REQUIRE(parsed);
    CHECK(parsed.value().type == netsim::IcmpTypeDestinationUnreachable);
    CHECK(parsed.value().code == netsim::IcmpCodeHostUnreachable);
    CHECK(parsed.value().quoted.size() == 548);
}

TEST_CASE("a parsed error gives back the quoted header and the echo in it", "[icmp]") {
    const std::vector<std::uint8_t> original = echo_packet(56);
    const std::vector<std::uint8_t> bytes = build_icmp_error(time_exceeded(original));
    const Result<IcmpMessage> message = parse_icmp_message(bytes);
    REQUIRE(message);
    const Result<IcmpError> error = parse_icmp_error(message.value());
    REQUIRE(error);
    CHECK(error.value().type == netsim::IcmpTypeTimeExceeded);
    CHECK(error.value().code == netsim::IcmpCodeTtlExceeded);
    CHECK(std::ranges::equal(error.value().quoted, original));

    const Result<netsim::QuotedPacket> quoted = netsim::read_quoted_packet(error.value().quoted);
    REQUIRE(quoted);
    CHECK(quoted.value().header.header.identification == 0x0102);
    CHECK(quoted.value().header.header.ttl == 1);
    CHECK(quoted.value().header.header.destination == netsim::make_ipv4_address(198, 51, 100, 1));
    CHECK(quoted.value().echo == netsim::QuotedEcho{false, 0x1234, 1});

    // RFC 792's minimum, the header and 8 bytes, is enough for the echo.
    const Result<netsim::QuotedPacket> minimum =
        netsim::read_quoted_packet(std::span{original}.first(28));
    REQUIRE(minimum);
    CHECK(minimum.value().echo == netsim::QuotedEcho{false, 0x1234, 1});
    const Result<netsim::QuotedPacket> short_of_it =
        netsim::read_quoted_packet(std::span{original}.first(27));
    REQUIRE(short_of_it);
    CHECK_FALSE(short_of_it.value().echo.has_value());
}

TEST_CASE("a quote that is not an echo, or no IPv4 header, says so", "[icmp]") {
    std::vector<std::uint8_t> original = echo_packet(56);
    // Too short for a header.
    CHECK_FALSE(netsim::read_quoted_packet(std::span{original}.first(19)));
    // A fragment after the first carries no ICMP header.
    std::vector<std::uint8_t> fragment = original;
    fragment[7] = 1; // fragment offset 1
    const Result<netsim::QuotedPacket> quoted_fragment = netsim::read_quoted_packet(fragment);
    REQUIRE(quoted_fragment);
    CHECK_FALSE(quoted_fragment.value().echo.has_value());
    // Not version 4.
    original[0] = 0x65;
    CHECK_FALSE(netsim::read_quoted_packet(original));
}

TEST_CASE("only types 3 and 11 parse as errors", "[icmp]") {
    const std::vector<std::uint8_t> echo = build_icmp_echo(example_echo({}));
    const Result<IcmpMessage> message = parse_icmp_message(echo);
    REQUIRE(message);
    const Result<IcmpError> error = parse_icmp_error(message.value());
    REQUIRE(!error);
    CHECK(error.error().message ==
          "ICMP message of type 8 code 0 is not a destination unreachable or time exceeded");
}

TEST_CASE("error types are those of Linux's table", "[icmp]") {
    // The queries and their answers are not errors; everything else is.
    for (unsigned type = 0; type <= 255; ++type) {
        const bool query = type == 0 || type == 8 || (type >= 13 && type <= 18);
        INFO("type " << type);
        CHECK(netsim::is_icmp_error_type(static_cast<std::uint8_t>(type)) == !query);
    }
}
