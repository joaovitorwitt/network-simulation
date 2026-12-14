#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using netsim::build_ipv4_packet;
using netsim::Ipv4Header;
using netsim::Ipv4Packet;
using netsim::make_ipv4_address;
using netsim::parse_ipv4_packet;
using netsim::read_ipv4_header;
using netsim::ReceivedIpv4Header;
using netsim::Result;

namespace {

// The ping of the issue: 192.0.2.1 to 192.0.2.2 (RFC 5737 documentation
// addresses), ICMP, TTL 64, identification 1, don't fragment.
Ipv4Header example_header() {
    Ipv4Header header;
    header.identification = 1;
    header.dont_fragment = true;
    header.ttl = 64;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = make_ipv4_address(192, 0, 2, 1);
    header.destination = make_ipv4_address(192, 0, 2, 2);
    return header;
}

// The header above with a 64-byte payload, as Wireshark shows it.
// clang-format off
constexpr std::array<std::uint8_t, 20> ExampleHeaderBytes{
    0x45,                   // version 4, header length 5 words
    0x00,                   // DSCP/ECN
    0x00, 0x54,             // total length 84 = 20 + 64
    0x00, 0x01,             // identification 1
    0x40, 0x00,             // flags: don't fragment; fragment offset 0
    0x40,                   // TTL 64
    0x01,                   // protocol 1, ICMP
    0xb6, 0xa4,             // header checksum
    0xc0, 0x00, 0x02, 0x01, // source 192.0.2.1
    0xc0, 0x00, 0x02, 0x02, // destination 192.0.2.2
};
// clang-format on

std::vector<std::uint8_t> payload_of(std::size_t size) {
    std::vector<std::uint8_t> payload(size);
    for (std::size_t i = 0; i < size; ++i) {
        payload[i] = static_cast<std::uint8_t>(i);
    }
    return payload;
}

// The example packet with a 64-byte payload. Empty if building failed, which
// the tests notice as a wrong size.
std::vector<std::uint8_t> example_packet() {
    Result<std::vector<std::uint8_t>> packet = build_ipv4_packet(example_header(), payload_of(64));
    return packet ? packet.value() : std::vector<std::uint8_t>{};
}

// Recomputes the checksum after a test changed the header, so that the change
// itself, not the checksum, is what the parser rejects.
void refresh_checksum(std::vector<std::uint8_t>& bytes) {
    const std::size_t header_bytes = std::min(std::size_t{bytes[0] & 0x0FU} * 4U, bytes.size());
    netsim::store_u16(bytes, 10, 0);
    const std::uint16_t checksum =
        netsim::internet_checksum(std::span<const std::uint8_t>{bytes}.first(header_bytes));
    netsim::store_u16(bytes, 10, checksum);
}

// The parser's error message, or "" when the packet parses.
std::string parse_error(std::span<const std::uint8_t> bytes) {
    const Result<Ipv4Packet> parsed = parse_ipv4_packet(bytes);
    return parsed ? std::string{} : parsed.error().message;
}

bool mentions(const std::string& message, const char* words) {
    return message.find(words) != std::string::npos;
}

} // namespace

TEST_CASE("the example header is written byte for byte", "[ipv4]") {
    const std::vector<std::uint8_t> packet = example_packet();

    REQUIRE(packet.size() == 84);
    REQUIRE(std::ranges::equal(std::span{packet}.first(20), ExampleHeaderBytes));
    REQUIRE(std::ranges::equal(std::span{packet}.subspan(20), payload_of(64)));
}

TEST_CASE("one less TTL changes the checksum", "[ipv4]") {
    Ipv4Header header = example_header();
    header.ttl = 63;

    Result<std::vector<std::uint8_t>> packet = build_ipv4_packet(header, payload_of(64));

    REQUIRE(packet);
    REQUIRE(packet.value()[8] == 63);
    REQUIRE(packet.value()[10] == 0xb7);
    REQUIRE(packet.value()[11] == 0xa4);
}

TEST_CASE("every built header checks out with internet_checksum", "[ipv4]") {
    const std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);

    REQUIRE(netsim::internet_checksum(std::span{packet}.first(20)) == 0);
}

TEST_CASE("the example parses back to its fields and payload", "[ipv4]") {
    const std::vector<std::uint8_t> packet = example_packet();

    Result<Ipv4Packet> parsed = parse_ipv4_packet(packet);

    REQUIRE(parsed);
    const ReceivedIpv4Header& received = parsed.value().received;
    REQUIRE(received.header == example_header());
    REQUIRE(received.version == 4);
    REQUIRE(received.header_length == 5);
    REQUIRE(received.total_length == 84);
    REQUIRE(received.checksum == 0xb6a4);
    REQUIRE(!received.reserved_flag);
    REQUIRE(std::ranges::equal(parsed.value().payload, payload_of(64)));
}

TEST_CASE("flags and fragment offset share two bytes", "[ipv4]") {
    Ipv4Header header = example_header();
    header.dont_fragment = false;
    header.more_fragments = true;
    header.fragment_offset = 0x1234;

    Result<std::vector<std::uint8_t>> packet = build_ipv4_packet(header, payload_of(8));
    REQUIRE(packet);
    REQUIRE(packet.value()[6] == 0x32); // 0x2000 (more fragments) | 0x1234
    REQUIRE(packet.value()[7] == 0x34);

    Result<Ipv4Packet> parsed = parse_ipv4_packet(packet.value());
    REQUIRE(parsed);
    REQUIRE(parsed.value().received.header == header);
}

TEST_CASE("the reserved flag is read but not rejected", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    packet[6] |= 0x80U;
    refresh_checksum(packet);

    Result<Ipv4Packet> parsed = parse_ipv4_packet(packet);

    REQUIRE(parsed);
    REQUIRE(parsed.value().received.reserved_flag);
    REQUIRE(parsed.value().received.header.dont_fragment);
}

TEST_CASE("Ethernet padding is cut off at the total length", "[ipv4]") {
    Result<std::vector<std::uint8_t>> packet = build_ipv4_packet(example_header(), payload_of(20));
    REQUIRE(packet);
    REQUIRE(packet.value().size() == 40);

    // A 40-byte packet is below Ethernet's 46-byte minimum payload, so the
    // frame carries 6 bytes of padding after it.
    const netsim::MacAddress mac1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
    const netsim::MacAddress mac2{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
    const netsim::EthernetHeader ethernet{mac2, mac1, netsim::EtherTypeIpv4};
    Result<std::vector<std::uint8_t>> frame =
        netsim::build_ethernet_frame(ethernet, packet.value());
    REQUIRE(frame);
    Result<netsim::EthernetFrame> received = netsim::parse_ethernet_frame(frame.value());
    REQUIRE(received);
    REQUIRE(received.value().payload.size() == 46);

    Result<Ipv4Packet> parsed = parse_ipv4_packet(received.value().payload);

    REQUIRE(parsed);
    REQUIRE(parsed.value().payload.size() == 20);
    REQUIRE(std::ranges::equal(parsed.value().payload, payload_of(20)));
}

TEST_CASE("19 bytes fail", "[ipv4]") {
    const std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);

    REQUIRE(!parse_ipv4_packet(std::span{packet}.first(19)));
    REQUIRE(!read_ipv4_header(std::span{packet}.first(19)));
    REQUIRE(!parse_ipv4_packet(std::span<const std::uint8_t>{}));
}

TEST_CASE("version 6 fails, but its fields can still be read", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    packet[0] = 0x65;
    refresh_checksum(packet);

    REQUIRE(mentions(parse_error(packet), "version"));

    // The inspector shows the broken packet anyway.
    Result<ReceivedIpv4Header> fields = read_ipv4_header(packet);
    REQUIRE(fields);
    REQUIRE(fields.value().version == 6);
    REQUIRE(fields.value().header == example_header());
    REQUIRE(!netsim::validate_ipv4_header(fields.value(), packet));
}

TEST_CASE("header length 4 fails", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    packet[0] = 0x44;
    refresh_checksum(packet);

    REQUIRE(mentions(parse_error(packet), "header length"));
}

TEST_CASE("any flipped bit in the header fails", "[ipv4]") {
    const std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);

    for (std::size_t bit = 0; bit < std::size_t{20} * 8; ++bit) {
        std::vector<std::uint8_t> broken = packet;
        broken[bit / 8] ^= static_cast<std::uint8_t>(0x80U >> (bit % 8));
        INFO("bit " << bit);
        REQUIRE(!parse_ipv4_packet(broken));
    }
}

TEST_CASE("a flipped bit in the TTL fails on the checksum", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    packet[8] ^= 0x01U;

    REQUIRE(mentions(parse_error(packet), "checksum"));
}

TEST_CASE("a total length larger than the data fails", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    netsim::store_u16(packet, 2, 85);
    refresh_checksum(packet);

    REQUIRE(mentions(parse_error(packet), "total length"));

    // The same packet with its last byte lost on the way.
    const std::vector<std::uint8_t> intact = example_packet();
    REQUIRE(mentions(parse_error(std::span{intact}.first(83)), "total length"));
}

TEST_CASE("a total length smaller than the header fails", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    netsim::store_u16(packet, 2, 19);
    refresh_checksum(packet);

    REQUIRE(mentions(parse_error(packet), "total length"));
}

TEST_CASE("options are skipped and the payload starts after them", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);

    // Four bytes of options: three No Operation (1) and End of Option List (0).
    constexpr std::array<std::uint8_t, 4> Options{0x01, 0x01, 0x01, 0x00};
    packet.insert(packet.begin() + 20, Options.begin(), Options.end());
    packet[0] = 0x46;                 // header length 6 words, 24 bytes
    netsim::store_u16(packet, 2, 88); // total length 84 + 4
    refresh_checksum(packet);         // over the 24 bytes, options included

    Result<Ipv4Packet> parsed = parse_ipv4_packet(packet);

    REQUIRE(parsed);
    REQUIRE(parsed.value().received.header_length == 6);
    REQUIRE(parsed.value().received.header == example_header());
    REQUIRE(std::ranges::equal(parsed.value().payload, payload_of(64)));
}

TEST_CASE("a header longer than the data received fails", "[ipv4]") {
    std::vector<std::uint8_t> packet = example_packet();
    REQUIRE(packet.size() == 84);
    packet[0] = 0x4F; // 15 words, 60 bytes
    refresh_checksum(packet);

    REQUIRE(!parse_ipv4_packet(std::span{packet}.first(40)));
}

TEST_CASE("building fails above 1500 bytes", "[ipv4]") {
    Result<std::vector<std::uint8_t>> largest =
        build_ipv4_packet(example_header(), payload_of(1480));
    REQUIRE(largest);
    REQUIRE(largest.value().size() == 1500);

    REQUIRE(!build_ipv4_packet(example_header(), payload_of(1481)));
}

TEST_CASE("building fails when the fragment offset needs more than 13 bits", "[ipv4]") {
    Ipv4Header header = example_header();
    header.fragment_offset = netsim::Ipv4MaxFragmentOffset;
    REQUIRE(build_ipv4_packet(header, payload_of(8)));

    header.fragment_offset = 0x2000;
    REQUIRE(!build_ipv4_packet(header, payload_of(8)));
}
