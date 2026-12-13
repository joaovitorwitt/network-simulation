#include <netsim/ethernet.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using netsim::BroadcastMac;
using netsim::build_ethernet_frame;
using netsim::EthernetFrame;
using netsim::EthernetHeader;
using netsim::MacAddress;
using netsim::parse_ethernet_frame;
using netsim::Result;

namespace {

// RFC 9542 reserves 00-00-5E-00-53-00 to -FF for documentation.
constexpr MacAddress DocMac1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress DocMac2{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};

std::vector<std::uint8_t> filled(std::size_t size, std::uint8_t value) {
    return std::vector<std::uint8_t>(size, value);
}

} // namespace

TEST_CASE("a short payload is padded with zeros to a 60-byte frame", "[ethernet]") {
    const EthernetHeader header{BroadcastMac, DocMac1, netsim::EtherTypeLocalExperimental1};
    const std::array<std::uint8_t, 2> payload{'h', 'i'};

    Result<std::vector<std::uint8_t>> frame = build_ethernet_frame(header, payload);

    REQUIRE(frame);
    const std::vector<std::uint8_t>& bytes = frame.value();
    REQUIRE(bytes.size() == 60);
    // clang-format off
    const std::vector<std::uint8_t> start{
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, // destination: broadcast
        0x00, 0x00, 0x5E, 0x00, 0x53, 0x01, // source
        0x88, 0xB5,                         // EtherType
        0x68, 0x69,                         // "hi"
        0x00,                               // first byte of padding
    };
    // clang-format on
    REQUIRE(std::equal(start.begin(), start.end(), bytes.begin()));
    REQUIRE(std::all_of(bytes.begin() + 16, bytes.end(), [](std::uint8_t b) { return b == 0; }));
}

TEST_CASE("payloads of 46 and 1500 bytes are not padded", "[ethernet]") {
    const EthernetHeader header{DocMac2, DocMac1, netsim::EtherTypeIpv4};

    Result<std::vector<std::uint8_t>> smallest = build_ethernet_frame(header, filled(46, 0xAB));
    REQUIRE(smallest);
    REQUIRE(smallest.value().size() == 60);
    REQUIRE(smallest.value().back() == 0xAB);

    Result<std::vector<std::uint8_t>> largest = build_ethernet_frame(header, filled(1500, 0xAB));
    REQUIRE(largest);
    REQUIRE(largest.value().size() == 1514);
    REQUIRE(largest.value().back() == 0xAB);
}

TEST_CASE("a payload of 1501 bytes fails", "[ethernet]") {
    const EthernetHeader header{DocMac2, DocMac1, netsim::EtherTypeIpv4};

    REQUIRE_FALSE(build_ethernet_frame(header, filled(1501, 0)));
}

TEST_CASE("building with a type below 0x0600 fails", "[ethernet]") {
    const EthernetHeader header{DocMac2, DocMac1, 0x05DC};

    REQUIRE_FALSE(build_ethernet_frame(header, filled(46, 0)));
}

TEST_CASE("parsing a frame shorter than the header fails", "[ethernet]") {
    REQUIRE_FALSE(parse_ethernet_frame(filled(13, 0)));
    REQUIRE_FALSE(parse_ethernet_frame(std::span<const std::uint8_t>{}));
}

TEST_CASE("parsing an 802.3 length in the type field fails", "[ethernet]") {
    std::vector<std::uint8_t> frame = filled(60, 0);
    frame[12] = 0x05; // 0x05DC = 1500, the largest 802.3 length
    frame[13] = 0xDC;

    REQUIRE_FALSE(parse_ethernet_frame(frame));

    frame[12] = 0x06; // 0x0600, the smallest EtherType, is accepted
    frame[13] = 0x00;
    REQUIRE(parse_ethernet_frame(frame));
}

TEST_CASE("a 42-byte frame, as captured on its sender, parses", "[ethernet]") {
    // An ARP request is 28 bytes: header plus 28 = 42, before the card pads it.
    std::vector<std::uint8_t> frame = filled(42, 0x11);
    std::ranges::copy(BroadcastMac.bytes, frame.begin());
    std::ranges::copy(DocMac1.bytes, frame.begin() + 6);
    frame[12] = 0x08;
    frame[13] = 0x06;

    Result<EthernetFrame> parsed = parse_ethernet_frame(frame);

    REQUIRE(parsed);
    REQUIRE(parsed.value().header.destination == BroadcastMac);
    REQUIRE(parsed.value().header.source == DocMac1);
    REQUIRE(parsed.value().header.ether_type == netsim::EtherTypeArp);
    REQUIRE(parsed.value().payload.size() == 28);
}

TEST_CASE("build then parse gives back the header and the padded payload", "[ethernet]") {
    const EthernetHeader header{DocMac2, DocMac1, netsim::EtherTypeLocalExperimental1};
    const std::array<std::uint8_t, 2> payload{'h', 'i'};
    Result<std::vector<std::uint8_t>> frame = build_ethernet_frame(header, payload);
    REQUIRE(frame);

    Result<EthernetFrame> parsed = parse_ethernet_frame(frame.value());

    REQUIRE(parsed);
    REQUIRE(parsed.value().header == header);
    const std::span<const std::uint8_t> back = parsed.value().payload;
    REQUIRE(back.size() == 46); // "hi" and 44 bytes of padding
    REQUIRE(back[0] == 'h');
    REQUIRE(back[1] == 'i');
    REQUIRE(std::all_of(back.begin() + 2, back.end(), [](std::uint8_t b) { return b == 0; }));
    // The payload is a view into the frame, not a copy.
    REQUIRE(back.data() == frame.value().data() + 14);
}
