#include <netsim/checksum.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using netsim::internet_checksum;

namespace {

// An IPv4 header (RFC 791) for an ICMP echo from 192.0.2.1 to 192.0.2.2
// (RFC 5737 documentation addresses), with the checksum field zeroed.
// clang-format off
constexpr std::array<std::uint8_t, 20> Ipv4Header{
    0x45, 0x00, 0x00, 0x54, // version 4, IHL 5, DSCP/ECN 0, total length 84
    0x00, 0x01, 0x40, 0x00, // identification 1, flags DF, fragment offset 0
    0x40, 0x01, 0x00, 0x00, // TTL 64, protocol 1 (ICMP), checksum 0
    0xc0, 0x00, 0x02, 0x01, // source 192.0.2.1
    0xc0, 0x00, 0x02, 0x02  // destination 192.0.2.2
};
// clang-format on

constexpr std::size_t TtlOffset = 8;
constexpr std::size_t ChecksumOffset = 10;

} // namespace

TEST_CASE("RFC 1071 numerical example", "[checksum]") {
    // RFC 1071, section 3: these bytes sum to ddf2; the checksum is its complement.
    constexpr std::array<std::uint8_t, 8> Data{0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7};
    REQUIRE(internet_checksum(Data) == 0x220d);
}

TEST_CASE("IPv4 header checksum", "[checksum]") {
    REQUIRE(internet_checksum(Ipv4Header) == 0xb6a4);

    SECTION("a different TTL changes the checksum") {
        std::array<std::uint8_t, 20> header = Ipv4Header;
        header[TtlOffset] = 0x3f;
        REQUIRE(internet_checksum(header) == 0xb7a4);
    }

    SECTION("verifying a header with its checksum filled in gives 0") {
        std::array<std::uint8_t, 20> header = Ipv4Header;
        header[ChecksumOffset] = 0xb6;
        header[ChecksumOffset + 1] = 0xa4;
        REQUIRE(internet_checksum(header) == 0);
    }
}

TEST_CASE("Odd length pads the last byte with a zero low byte", "[checksum]") {
    constexpr std::array<std::uint8_t, 3> Data{0x01, 0x02, 0x03};
    REQUIRE(internet_checksum(Data) == 0xfbfd);
}

TEST_CASE("Carries wrap around into bit 0", "[checksum]") {
    // ffff + ffff = 1fffe; folding the carry gives fffe + 1 = ffff, whose
    // complement is 0.
    constexpr std::array<std::uint8_t, 4> Data{0xff, 0xff, 0xff, 0xff};
    REQUIRE(internet_checksum(Data) == 0x0000);
}

TEST_CASE("Empty data", "[checksum]") {
    REQUIRE(internet_checksum(std::span<const std::uint8_t>{}) == 0xffff);
}
