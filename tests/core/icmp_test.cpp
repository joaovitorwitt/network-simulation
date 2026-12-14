#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/icmp.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using netsim::build_icmp_echo;
using netsim::IcmpEcho;
using netsim::IcmpMessage;
using netsim::parse_icmp_echo;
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
