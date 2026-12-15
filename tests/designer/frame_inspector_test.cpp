#include <netsim/arp.hpp>
#include <netsim/dissect.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "frame_inspector.hpp"

using netsim::Dissection;
using netsim::MacAddress;
namespace designer = netsim::designer;

namespace {

// Documentation MAC addresses (RFC 9542) and IPv4 addresses (RFC 5737).
constexpr MacAddress MacA{{0x00, 0x00, 0x5e, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5e, 0x00, 0x53, 0x02}};
constexpr netsim::Ipv4Address IpA = netsim::make_ipv4_address(192, 0, 2, 1);
constexpr netsim::Ipv4Address IpB = netsim::make_ipv4_address(192, 0, 2, 2);

std::vector<std::uint8_t> ethernet_frame(const MacAddress& destination, std::uint16_t type,
                                         std::span<const std::uint8_t> payload) {
    netsim::EthernetHeader header;
    header.destination = destination;
    header.source = MacA;
    header.ether_type = type;
    return netsim::build_ethernet_frame(header, payload).value();
}

// 42 bytes of ARP, padded to 60: bytes 42 to 59 are padding.
std::vector<std::uint8_t> arp_request_frame() {
    const netsim::ArpPacket request = netsim::make_arp_request(MacA, IpA, IpB);
    return ethernet_frame(netsim::BroadcastMac, netsim::EtherTypeArp,
                          netsim::build_arp_packet(request));
}

// An echo request with 56 bytes of data: 98 bytes in all, as Linux sends.
std::vector<std::uint8_t> echo_request_frame() {
    const std::vector<std::uint8_t> data(56, 0x61);
    netsim::IcmpEcho echo;
    echo.identifier = 0x1234;
    echo.sequence = 1;
    echo.data = data;
    const std::vector<std::uint8_t> icmp = netsim::build_icmp_echo(echo);
    netsim::Ipv4Header header;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = IpA;
    header.destination = IpB;
    const std::vector<std::uint8_t> packet = netsim::build_ipv4_packet(header, icmp).value();
    return ethernet_frame(MacB, netsim::EtherTypeIpv4, packet);
}

// The label of the node a byte selects, or "" when none.
std::string label_at(const Dissection& dissection, std::size_t byte) {
    const std::optional<std::size_t> node = designer::node_at_byte(dissection, byte);
    return node.has_value() ? dissection.nodes[*node].label : std::string{};
}

// The bytes 0, 1, 2, ... up to size - 1.
std::vector<std::uint8_t> counting_bytes(std::size_t size) {
    std::vector<std::uint8_t> bytes(size);
    for (std::size_t i = 0; i < size; ++i) {
        bytes[i] = static_cast<std::uint8_t>(i);
    }
    return bytes;
}

} // namespace

TEST_CASE("a byte selects the deepest field that covers it", "[frame_inspector]") {
    const Dissection dissection = netsim::dissect_frame(echo_request_frame());
    CHECK(label_at(dissection, 0) == "Destination");
    CHECK(label_at(dissection, 13) == "Type");
    CHECK(label_at(dissection, 22) == "Time to Live");
    CHECK(label_at(dissection, 36) == "Checksum");
    CHECK(label_at(dissection, 97) == "Data");
}

TEST_CASE("a byte shared by two fields selects the first", "[frame_inspector]") {
    const Dissection dissection = netsim::dissect_frame(echo_request_frame());
    // Byte 14 holds the version (high 4 bits) and the header length (low 4).
    CHECK(label_at(dissection, 14) == "Version");
    // Byte 20 holds the flags, each a child of "Flags", and the top of the
    // fragment offset: the deepest, the first flag, wins.
    CHECK(label_at(dissection, 20) == "Reserved bit");
    // Byte 21 belongs to the fragment offset alone.
    CHECK(label_at(dissection, 21) == "Fragment Offset");
}

TEST_CASE("a padding byte selects the padding", "[frame_inspector]") {
    const Dissection dissection = netsim::dissect_frame(arp_request_frame());
    CHECK(label_at(dissection, 41) == "Target IP address");
    CHECK(label_at(dissection, 42) == "Padding");
    CHECK(label_at(dissection, 59) == "Padding");
    CHECK(label_at(dissection, 60).empty()); // past the end of the frame
}

TEST_CASE("a subtree ends at the next node as shallow as its root", "[frame_inspector]") {
    const Dissection dissection = netsim::dissect_frame(arp_request_frame());
    REQUIRE(dissection.nodes.size() > 6);
    // Ethernet II: destination, source, type, padding; then ARP.
    CHECK(designer::subtree_end(dissection, 0) == 5);
    CHECK(dissection.nodes[5].label.starts_with("Address Resolution Protocol"));
    CHECK(designer::subtree_end(dissection, 1) == 2); // a field has no children
    CHECK(designer::subtree_end(dissection, 5) == dissection.nodes.size());
    CHECK(designer::in_subtree(dissection, 0, 4));
    CHECK(designer::in_subtree(dissection, 0, 0));
    CHECK(!designer::in_subtree(dissection, 0, 5));
    CHECK(!designer::in_subtree(dissection, 1, 2));
}

TEST_CASE("the byte view shows one byte", "[frame_inspector]") {
    const std::vector<std::uint8_t> frame{0xff};
    REQUIRE(designer::byte_view_line_count(frame.size()) == 1);
    // The character stays in its column, as on a full line.
    CHECK(designer::byte_view_line(frame, 0) == "0000  ff" + std::string(49, ' ') + ".");
}

TEST_CASE("the byte view shows 16 bytes on one line", "[frame_inspector]") {
    const std::vector<std::uint8_t> frame = counting_bytes(16);
    REQUIRE(designer::byte_view_line_count(frame.size()) == 1);
    CHECK(designer::byte_view_line(frame, 0) ==
          "0000  00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f   ........ ........");
}

TEST_CASE("the byte view starts a new line at the 17th byte", "[frame_inspector]") {
    const std::vector<std::uint8_t> frame = counting_bytes(17);
    REQUIRE(designer::byte_view_line_count(frame.size()) == 2);
    CHECK(designer::byte_view_line(frame, 0) ==
          "0000  00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f   ........ ........");
    CHECK(designer::byte_view_line(frame, 1) == "0010  10" + std::string(49, ' ') + ".");
}

TEST_CASE("the byte view shows a 98-byte ping in 7 lines", "[frame_inspector]") {
    const std::vector<std::uint8_t> frame = counting_bytes(98);
    REQUIRE(designer::byte_view_line_count(frame.size()) == 7);
    // Printable ASCII shows as itself.
    CHECK(designer::byte_view_line(frame, 2) ==
          "0020  20 21 22 23 24 25 26 27  28 29 2a 2b 2c 2d 2e 2f    !\"#$%&' ()*+,-./");
    CHECK(designer::byte_view_line(frame, 6) == "0060  60 61" + std::string(46, ' ') + "`a");
    CHECK(designer::byte_view_line_count(0) == 0);
}

TEST_CASE("each byte of a line has a column in both halves", "[frame_inspector]") {
    CHECK(designer::hex_column(0) == 6);
    CHECK(designer::hex_column(7) == 27);
    CHECK(designer::hex_column(8) == 31); // after the gap
    CHECK(designer::hex_column(15) == 52);
    CHECK(designer::ascii_column(0) == 57);
    CHECK(designer::ascii_column(8) == 66);
    CHECK(designer::ascii_column(15) == 73);

    CHECK(designer::column_at_character(6) == std::optional<std::size_t>{0});
    CHECK(designer::column_at_character(7) == std::optional<std::size_t>{0});
    CHECK(designer::column_at_character(53) == std::optional<std::size_t>{15});
    CHECK(designer::column_at_character(73) == std::optional<std::size_t>{15});
    CHECK(!designer::column_at_character(0).has_value());  // the offset
    CHECK(!designer::column_at_character(8).has_value());  // between two bytes
    CHECK(!designer::column_at_character(30).has_value()); // the gap
    CHECK(!designer::column_at_character(65).has_value()); // the gap on the right
}

TEST_CASE("a field with a problem says it in words", "[frame_inspector]") {
    netsim::DissectionNode node;
    node.depth = 1;
    node.label = "Version";
    node.value = "5";
    node.bits = "0101 ....";
    node.problem = "expected 4";
    CHECK(designer::inspector_line(node) == "0101 .... = Version: 5 [expected 4]");
    // A checksum's value already carries its problem: not said twice.
    node.label = "Header Checksum";
    node.value = "0x0000 [incorrect, should be 0xb7e0]";
    node.bits.clear();
    node.problem = "incorrect, should be 0xb7e0";
    CHECK(designer::inspector_line(node) ==
          "Header Checksum: 0x0000 [incorrect, should be 0xb7e0]");
    node.problem.reset();
    node.value = "0xb7e0 [correct]";
    CHECK(designer::inspector_line(node) == "Header Checksum: 0xb7e0 [correct]");
}
