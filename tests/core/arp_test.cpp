#include <netsim/arp.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

using netsim::ArpPacket;
using netsim::build_arp_packet;
using netsim::MacAddress;
using netsim::make_arp_request;
using netsim::make_ipv4_address;
using netsim::parse_arp_packet;
using netsim::Result;

namespace {

// RFC 9542 (MAC) and RFC 5737 (IPv4) documentation addresses.
constexpr MacAddress DocMac1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress DocMac2{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};

constexpr ArpPacket Request =
    make_arp_request(DocMac1, make_ipv4_address(192, 0, 2, 1), make_ipv4_address(192, 0, 2, 2));

// The request above, byte by byte.
// clang-format off
constexpr std::array<std::uint8_t, 28> RequestBytes{
    0x00, 0x01,                         // hardware type: Ethernet
    0x08, 0x00,                         // protocol type: IPv4
    0x06, 0x04,                         // address lengths: 6 and 4
    0x00, 0x01,                         // operation: request
    0x00, 0x00, 0x5e, 0x00, 0x53, 0x01, // sender MAC
    0xc0, 0x00, 0x02, 0x01,             // sender IP 192.0.2.1
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // target MAC: unknown, zeros
    0xc0, 0x00, 0x02, 0x02,             // target IP 192.0.2.2
};
// clang-format on

// A copy that a test can change.
std::vector<std::uint8_t> request_bytes() {
    return {RequestBytes.begin(), RequestBytes.end()};
}

} // namespace

TEST_CASE("a request is written as RFC 826 lays it out", "[arp]") {
    REQUIRE(std::ranges::equal(build_arp_packet(Request), RequestBytes));
}

TEST_CASE("a request parses back to the same packet", "[arp]") {
    Result<ArpPacket> parsed = parse_arp_packet(RequestBytes);

    REQUIRE(parsed);
    REQUIRE(parsed.value() == Request);
    REQUIRE(parsed.value().operation == netsim::ArpOperationRequest);
    REQUIRE(parsed.value().target_mac == MacAddress{});
}

TEST_CASE("a reply round-trips", "[arp]") {
    ArpPacket reply;
    reply.operation = netsim::ArpOperationReply;
    reply.sender_mac = DocMac2;
    reply.sender_ip = make_ipv4_address(192, 0, 2, 2);
    reply.target_mac = DocMac1;
    reply.target_ip = make_ipv4_address(192, 0, 2, 1);

    Result<ArpPacket> parsed = parse_arp_packet(build_arp_packet(reply));

    REQUIRE(parsed);
    REQUIRE(parsed.value() == reply);
}

TEST_CASE("in an Ethernet frame a request is 60 bytes and still parses", "[arp]") {
    const netsim::EthernetHeader header{netsim::BroadcastMac, DocMac1, netsim::EtherTypeArp};
    Result<std::vector<std::uint8_t>> frame = netsim::build_ethernet_frame(header, RequestBytes);
    REQUIRE(frame);
    REQUIRE(frame.value().size() == 60);

    Result<netsim::EthernetFrame> ethernet = netsim::parse_ethernet_frame(frame.value());
    REQUIRE(ethernet);
    REQUIRE(ethernet.value().payload.size() == 46); // 28 bytes of ARP, 18 of padding

    Result<ArpPacket> parsed = parse_arp_packet(ethernet.value().payload);
    REQUIRE(parsed);
    REQUIRE(parsed.value() == Request);
}

TEST_CASE("27 bytes fail", "[arp]") {
    const std::span<const std::uint8_t> short_packet =
        std::span<const std::uint8_t>{RequestBytes}.first(27);

    REQUIRE(!parse_arp_packet(short_packet));
    REQUIRE(!parse_arp_packet(std::span<const std::uint8_t>{}));
}

TEST_CASE("a wrong hardware type fails", "[arp]") {
    std::vector<std::uint8_t> bytes = request_bytes();
    bytes[1] = 0x06; // IEEE 802 networks

    REQUIRE(!parse_arp_packet(bytes));
}

TEST_CASE("a wrong protocol type fails", "[arp]") {
    std::vector<std::uint8_t> bytes = request_bytes();
    bytes[2] = 0x86; // 0x86DD, IPv6
    bytes[3] = 0xDD;

    REQUIRE(!parse_arp_packet(bytes));
}

TEST_CASE("wrong address lengths fail", "[arp]") {
    std::vector<std::uint8_t> hardware = request_bytes();
    hardware[4] = 8;
    REQUIRE(!parse_arp_packet(hardware));

    std::vector<std::uint8_t> protocol = request_bytes();
    protocol[5] = 16;
    REQUIRE(!parse_arp_packet(protocol));
}

TEST_CASE("an unknown operation parses", "[arp]") {
    std::vector<std::uint8_t> bytes = request_bytes();
    bytes[7] = 9; // not a request nor a reply: the receiver ignores it

    Result<ArpPacket> parsed = parse_arp_packet(bytes);

    REQUIRE(parsed);
    REQUIRE(parsed.value().operation == 9);
}
