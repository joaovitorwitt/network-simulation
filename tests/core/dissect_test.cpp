#include <netsim/arp.hpp>
#include <netsim/dissect.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using netsim::ArpPacket;
using netsim::Dissection;
using netsim::DissectionNode;
using netsim::FrameSummary;
using netsim::Ipv4Address;
using netsim::MacAddress;

namespace {

constexpr MacAddress MacA{{0x00, 0x00, 0x5e, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5e, 0x00, 0x53, 0x02}};
constexpr Ipv4Address IpA = netsim::make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = netsim::make_ipv4_address(192, 0, 2, 2);

std::vector<std::uint8_t> ethernet_frame(const MacAddress& destination, const MacAddress& source,
                                         std::uint16_t type,
                                         std::span<const std::uint8_t> payload) {
    netsim::EthernetHeader header;
    header.destination = destination;
    header.source = source;
    header.ether_type = type;
    return netsim::build_ethernet_frame(header, payload).value();
}

// A 60-byte frame: 14 header + 28 ARP + 18 padding.
std::vector<std::uint8_t> arp_request_frame() {
    const ArpPacket request = netsim::make_arp_request(MacA, IpA, IpB);
    return ethernet_frame(netsim::BroadcastMac, MacA, netsim::EtherTypeArp,
                          netsim::build_arp_packet(request));
}

std::vector<std::uint8_t> arp_reply_frame() {
    ArpPacket reply;
    reply.operation = netsim::ArpOperationReply;
    reply.sender_mac = MacB;
    reply.sender_ip = IpB;
    reply.target_mac = MacA;
    reply.target_ip = IpA;
    return ethernet_frame(MacA, MacB, netsim::EtherTypeArp, netsim::build_arp_packet(reply));
}

// 00 01 02 ... 37: 56 bytes, the default size of Linux ping's data.
std::vector<std::uint8_t> ping_data() {
    std::vector<std::uint8_t> data(56);
    for (std::size_t i = 0; i < data.size(); ++i) {
        data[i] = static_cast<std::uint8_t>(i);
    }
    return data;
}

// A 98-byte frame: 14 Ethernet + 20 IPv4 + 8 ICMP + 56 data. A request from A
// to B with DF set, as Linux sends it; a reply from B to A without it.
std::vector<std::uint8_t> echo_frame(bool is_reply) {
    const std::vector<std::uint8_t> data = ping_data();
    netsim::IcmpEcho echo;
    echo.is_reply = is_reply;
    echo.identifier = 0x1234;
    echo.sequence = 1;
    echo.data = data;
    const std::vector<std::uint8_t> icmp = netsim::build_icmp_echo(echo);

    netsim::Ipv4Header header;
    header.identification = is_reply ? 0x3fe9 : 0x1c46;
    header.dont_fragment = !is_reply;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = is_reply ? IpB : IpA;
    header.destination = is_reply ? IpA : IpB;
    const std::vector<std::uint8_t> packet = netsim::build_ipv4_packet(header, icmp).value();
    return ethernet_frame(is_reply ? MacA : MacB, is_reply ? MacB : MacA, netsim::EtherTypeIpv4,
                          packet);
}

struct ExpectedNode {
    std::uint32_t depth;
    std::string_view label;
    std::string_view value;
    std::size_t offset;
    std::size_t length;
    std::string_view bits;
};

// Every difference between the nodes and the expected ones, one per line;
// empty when they match. Valid frames have no problems.
std::string differences(const std::vector<DissectionNode>& nodes,
                        std::span<const ExpectedNode> expected) {
    std::string text;
    if (nodes.size() != expected.size()) {
        text += "got " + std::to_string(nodes.size()) + " nodes, expected " +
                std::to_string(expected.size()) + "\n";
    }
    for (std::size_t i = 0; i < nodes.size() && i < expected.size(); ++i) {
        const DissectionNode& node = nodes[i];
        const ExpectedNode& want = expected[i];
        const bool same = node.depth == want.depth && node.label == want.label &&
                          node.value == want.value && node.offset == want.offset &&
                          node.length == want.length && node.bits == want.bits &&
                          !node.problem.has_value();
        if (!same) {
            text += "node " + std::to_string(i) + ": got " + std::to_string(node.depth) + " [" +
                    node.label + "] [" + node.value + "] " + std::to_string(node.offset) + "+" +
                    std::to_string(node.length) + " [" + node.bits + "] " +
                    node.problem.value_or("") + "\n";
        }
    }
    return text;
}

// The fields with no children: a node is a leaf when the next one is not
// deeper.
bool is_leaf(std::span<const DissectionNode> nodes, std::size_t index) {
    return index + 1 == nodes.size() || nodes[index + 1].depth <= nodes[index].depth;
}

// The bytes of the frame no leaf covers, as a list of offsets.
std::string uncovered_bytes(std::span<const DissectionNode> nodes, std::size_t frame_size) {
    std::vector<bool> covered(frame_size, false);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (!is_leaf(nodes, i)) {
            continue;
        }
        for (std::size_t b = nodes[i].offset; b < nodes[i].offset + nodes[i].length; ++b) {
            if (b < frame_size) {
                covered[b] = true;
            }
        }
    }
    std::string text;
    for (std::size_t b = 0; b < frame_size; ++b) {
        if (!covered[b]) {
            text += std::to_string(b) + " ";
        }
    }
    return text;
}

std::size_t problem_count(std::span<const DissectionNode> nodes) {
    std::size_t count = 0;
    for (const DissectionNode& node : nodes) {
        if (node.problem.has_value()) {
            ++count;
        }
    }
    return count;
}

const DissectionNode* find_node(std::span<const DissectionNode> nodes, std::string_view label) {
    for (const DissectionNode& node : nodes) {
        if (node.label == label) {
            return &node;
        }
    }
    return nullptr;
}

FrameSummary summary_of(std::string_view protocol, std::string_view source,
                        std::string_view destination, std::string_view info) {
    FrameSummary summary;
    summary.protocol = protocol;
    summary.source = source;
    summary.destination = destination;
    summary.info = info;
    return summary;
}

// clang-format off
constexpr std::array ArpRequestNodes{
    ExpectedNode{0, "Ethernet II", "Src: 00:00:5e:00:53:01, Dst: ff:ff:ff:ff:ff:ff", 0, 14, ""},
    ExpectedNode{1, "Destination", "ff:ff:ff:ff:ff:ff", 0, 6, ""},
    ExpectedNode{1, "Source", "00:00:5e:00:53:01", 6, 6, ""},
    ExpectedNode{1, "Type", "ARP (0x0806)", 12, 2, ""},
    ExpectedNode{1, "Padding", "000000000000000000000000000000000000", 42, 18, ""},
    ExpectedNode{0, "Address Resolution Protocol (request)", "", 14, 28, ""},
    ExpectedNode{1, "Hardware type", "Ethernet (1)", 14, 2, ""},
    ExpectedNode{1, "Protocol type", "IPv4 (0x0800)", 16, 2, ""},
    ExpectedNode{1, "Hardware size", "6", 18, 1, ""},
    ExpectedNode{1, "Protocol size", "4", 19, 1, ""},
    ExpectedNode{1, "Opcode", "request (1)", 20, 2, ""},
    ExpectedNode{1, "Sender MAC address", "00:00:5e:00:53:01", 22, 6, ""},
    ExpectedNode{1, "Sender IP address", "192.0.2.1", 28, 4, ""},
    ExpectedNode{1, "Target MAC address", "00:00:00:00:00:00", 32, 6, ""},
    ExpectedNode{1, "Target IP address", "192.0.2.2", 38, 4, ""},
};

// The checksums were computed by hand: for the IPv4 header, the 16-bit words
// 4500 0054 1c46 4000 4001 c000 0201 c000 0202 add up to 0x2659e; folded,
// 0x65a0; inverted, 0x9a5f.
constexpr std::array EchoRequestNodes{
    ExpectedNode{0, "Ethernet II", "Src: 00:00:5e:00:53:01, Dst: 00:00:5e:00:53:02", 0, 14, ""},
    ExpectedNode{1, "Destination", "00:00:5e:00:53:02", 0, 6, ""},
    ExpectedNode{1, "Source", "00:00:5e:00:53:01", 6, 6, ""},
    ExpectedNode{1, "Type", "IPv4 (0x0800)", 12, 2, ""},
    ExpectedNode{0, "Internet Protocol Version 4", "Src: 192.0.2.1, Dst: 192.0.2.2", 14, 20, ""},
    ExpectedNode{1, "Version", "4", 14, 1, "0100 ...."},
    ExpectedNode{1, "Header Length", "20 bytes (5)", 14, 1, ".... 0101"},
    ExpectedNode{1, "Differentiated Services Field", "0x00 (DSCP: CS0, ECN: Not-ECT)", 15, 1, ""},
    ExpectedNode{2, "Differentiated Services Codepoint", "Default (0)", 15, 1, "0000 00.."},
    ExpectedNode{2, "Explicit Congestion Notification", "Not ECN-Capable Transport (0)", 15, 1, ".... ..00"},
    ExpectedNode{1, "Total Length", "84", 16, 2, ""},
    ExpectedNode{1, "Identification", "0x1c46 (7238)", 18, 2, ""},
    ExpectedNode{1, "Flags", "0x2, Don't fragment", 20, 1, "010. ...."},
    ExpectedNode{2, "Reserved bit", "Not set", 20, 1, "0... ...."},
    ExpectedNode{2, "Don't fragment", "Set", 20, 1, ".1.. ...."},
    ExpectedNode{2, "More fragments", "Not set", 20, 1, "..0. ...."},
    ExpectedNode{1, "Fragment Offset", "0", 20, 2, "...0 0000 0000 0000"},
    ExpectedNode{1, "Time to Live", "64", 22, 1, ""},
    ExpectedNode{1, "Protocol", "ICMP (1)", 23, 1, ""},
    ExpectedNode{1, "Header Checksum", "0x9a5f [correct]", 24, 2, ""},
    ExpectedNode{1, "Source Address", "192.0.2.1", 26, 4, ""},
    ExpectedNode{1, "Destination Address", "192.0.2.2", 30, 4, ""},
    ExpectedNode{0, "Internet Control Message Protocol", "", 34, 64, ""},
    ExpectedNode{1, "Type", "8 (Echo (ping) request)", 34, 1, ""},
    ExpectedNode{1, "Code", "0", 35, 1, ""},
    ExpectedNode{1, "Checksum", "0xeeb7 [correct]", 36, 2, ""},
    ExpectedNode{1, "Identifier", "4660 (0x1234)", 38, 2, ""},
    ExpectedNode{1, "Sequence Number", "1 (0x0001)", 40, 2, ""},
    ExpectedNode{1, "Data (56 bytes)", "", 42, 56, ""},
    ExpectedNode{2, "Data", "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f...", 42, 56, ""},
};

constexpr std::array EchoReplyNodes{
    ExpectedNode{0, "Ethernet II", "Src: 00:00:5e:00:53:02, Dst: 00:00:5e:00:53:01", 0, 14, ""},
    ExpectedNode{1, "Destination", "00:00:5e:00:53:01", 0, 6, ""},
    ExpectedNode{1, "Source", "00:00:5e:00:53:02", 6, 6, ""},
    ExpectedNode{1, "Type", "IPv4 (0x0800)", 12, 2, ""},
    ExpectedNode{0, "Internet Protocol Version 4", "Src: 192.0.2.2, Dst: 192.0.2.1", 14, 20, ""},
    ExpectedNode{1, "Version", "4", 14, 1, "0100 ...."},
    ExpectedNode{1, "Header Length", "20 bytes (5)", 14, 1, ".... 0101"},
    ExpectedNode{1, "Differentiated Services Field", "0x00 (DSCP: CS0, ECN: Not-ECT)", 15, 1, ""},
    ExpectedNode{2, "Differentiated Services Codepoint", "Default (0)", 15, 1, "0000 00.."},
    ExpectedNode{2, "Explicit Congestion Notification", "Not ECN-Capable Transport (0)", 15, 1, ".... ..00"},
    ExpectedNode{1, "Total Length", "84", 16, 2, ""},
    ExpectedNode{1, "Identification", "0x3fe9 (16361)", 18, 2, ""},
    ExpectedNode{1, "Flags", "0x0", 20, 1, "000. ...."},
    ExpectedNode{2, "Reserved bit", "Not set", 20, 1, "0... ...."},
    ExpectedNode{2, "Don't fragment", "Not set", 20, 1, ".0.. ...."},
    ExpectedNode{2, "More fragments", "Not set", 20, 1, "..0. ...."},
    ExpectedNode{1, "Fragment Offset", "0", 20, 2, "...0 0000 0000 0000"},
    ExpectedNode{1, "Time to Live", "64", 22, 1, ""},
    ExpectedNode{1, "Protocol", "ICMP (1)", 23, 1, ""},
    ExpectedNode{1, "Header Checksum", "0xb6bc [correct]", 24, 2, ""},
    ExpectedNode{1, "Source Address", "192.0.2.2", 26, 4, ""},
    ExpectedNode{1, "Destination Address", "192.0.2.1", 30, 4, ""},
    ExpectedNode{0, "Internet Control Message Protocol", "", 34, 64, ""},
    ExpectedNode{1, "Type", "0 (Echo (ping) reply)", 34, 1, ""},
    ExpectedNode{1, "Code", "0", 35, 1, ""},
    ExpectedNode{1, "Checksum", "0xf6b7 [correct]", 36, 2, ""},
    ExpectedNode{1, "Identifier", "4660 (0x1234)", 38, 2, ""},
    ExpectedNode{1, "Sequence Number", "1 (0x0001)", 40, 2, ""},
    ExpectedNode{1, "Data (56 bytes)", "", 42, 56, ""},
    ExpectedNode{2, "Data", "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f...", 42, 56, ""},
};
// clang-format on

} // namespace

TEST_CASE("an ARP request is dissected field by field", "[dissect]") {
    const std::vector<std::uint8_t> frame = arp_request_frame();
    REQUIRE(frame.size() == 60);
    CHECK(differences(netsim::dissect_frame(frame).nodes, ArpRequestNodes) == std::string{});
}

TEST_CASE("an echo request is dissected field by field", "[dissect]") {
    const std::vector<std::uint8_t> frame = echo_frame(false);
    REQUIRE(frame.size() == 98);
    CHECK(differences(netsim::dissect_frame(frame).nodes, EchoRequestNodes) == std::string{});
}

TEST_CASE("an echo reply is dissected field by field", "[dissect]") {
    const std::vector<std::uint8_t> frame = echo_frame(true);
    CHECK(differences(netsim::dissect_frame(frame).nodes, EchoReplyNodes) == std::string{});
}

TEST_CASE("the padding of a 60-byte ARP frame is its own node", "[dissect]") {
    const Dissection dissection = netsim::dissect_frame(arp_request_frame());
    const DissectionNode* padding = find_node(dissection.nodes, "Padding");
    REQUIRE(padding != nullptr);
    CHECK(padding->offset == 42);
    CHECK(padding->length == 18);
    // A field of Ethernet, as in Wireshark, not part of ARP.
    CHECK(padding->depth == 1);
}

TEST_CASE("every byte of a valid frame is covered by a field", "[dissect]") {
    const std::array frames{
        arp_request_frame(),
        arp_reply_frame(),
        echo_frame(false),
        echo_frame(true),
    };
    for (const std::vector<std::uint8_t>& frame : frames) {
        const Dissection dissection = netsim::dissect_frame(frame);
        INFO(dissection.summary.info);
        CHECK(uncovered_bytes(dissection.nodes, frame.size()) == std::string{});
        CHECK(problem_count(dissection.nodes) == 0);
    }
}

TEST_CASE("a frame cut at any length still gives what can be read", "[dissect]") {
    const std::vector<std::uint8_t> whole = echo_frame(false);
    for (std::size_t length = 0; length < whole.size(); ++length) {
        INFO("frame cut to " << length << " bytes");
        const std::span<const std::uint8_t> cut = std::span{whole}.first(length);
        const Dissection dissection = netsim::dissect_frame(cut);

        REQUIRE(!dissection.nodes.empty());
        CHECK(dissection.nodes.front().label == "Ethernet II");
        // Nothing points past the bytes there are.
        for (const DissectionNode& node : dissection.nodes) {
            CHECK(node.offset + node.length <= length);
        }
        // Something says the frame is incomplete.
        CHECK(problem_count(dissection.nodes) > 0);
        CHECK(dissection.summary.info.ends_with("[Malformed Packet]"));
    }
}

TEST_CASE("a frame cut in a field marks that field", "[dissect]") {
    // 25 bytes: Ethernet, then 11 bytes of IPv4, which end in the middle of
    // Header Checksum (bytes 24 and 25).
    const std::vector<std::uint8_t> whole = echo_frame(false);
    const Dissection dissection = netsim::dissect_frame(std::span{whole}.first(25));
    const DissectionNode& last = dissection.nodes.back();
    CHECK(last.label == "Header Checksum");
    CHECK(last.offset == 24);
    CHECK(last.length == 1);
    CHECK(last.problem == "cut short: needs 2 bytes, 1 received");
    const DissectionNode* total_length = find_node(dissection.nodes, "Total Length");
    REQUIRE(total_length != nullptr);
    CHECK(total_length->problem == "more than the 11 bytes received");
}

TEST_CASE("a wrong IPv4 checksum is marked on the checksum field", "[dissect]") {
    std::vector<std::uint8_t> frame = echo_frame(false);
    frame[24] = 0;
    frame[25] = 0;
    const Dissection dissection = netsim::dissect_frame(frame);
    const DissectionNode* checksum = find_node(dissection.nodes, "Header Checksum");
    REQUIRE(checksum != nullptr);
    CHECK(checksum->value == "0x0000 [incorrect, should be 0x9a5f]");
    CHECK(checksum->problem == "incorrect, should be 0x9a5f");
    CHECK(problem_count(dissection.nodes) == 1);
    // The rest is still read: Wireshark goes on to ICMP too.
    CHECK(dissection.summary.protocol == "ICMP");
}

TEST_CASE("a wrong ICMP checksum is marked on its checksum field", "[dissect]") {
    std::vector<std::uint8_t> frame = echo_frame(false);
    frame.back() ^= 0xFFU; // a corrupted data byte
    const Dissection dissection = netsim::dissect_frame(frame);
    const DissectionNode* checksum = find_node(dissection.nodes, "Checksum");
    REQUIRE(checksum != nullptr);
    CHECK(checksum->problem.has_value());
    CHECK(problem_count(dissection.nodes) == 1);
}

TEST_CASE("frames are summarized in one line", "[dissect]") {
    CHECK(netsim::dissect_frame(arp_request_frame()).summary ==
          summary_of("ARP", "00:00:5e:00:53:01", "ff:ff:ff:ff:ff:ff",
                     "Who has 192.0.2.2? Tell 192.0.2.1"));
    CHECK(netsim::dissect_frame(arp_reply_frame()).summary ==
          summary_of("ARP", "00:00:5e:00:53:02", "00:00:5e:00:53:01",
                     "192.0.2.2 is at 00:00:5e:00:53:02"));
    CHECK(netsim::dissect_frame(echo_frame(false)).summary ==
          summary_of("ICMP", "192.0.2.1", "192.0.2.2",
                     "Echo (ping) request  id=0x1234, seq=1, ttl=64"));
    CHECK(netsim::dissect_frame(echo_frame(true)).summary ==
          summary_of("ICMP", "192.0.2.2", "192.0.2.1",
                     "Echo (ping) reply    id=0x1234, seq=1, ttl=64"));
}

TEST_CASE("an unknown EtherType carries Data", "[dissect]") {
    const std::array<std::uint8_t, 3> payload{0xde, 0xad, 0x01};
    const std::vector<std::uint8_t> frame =
        ethernet_frame(MacB, MacA, netsim::EtherTypeLocalExperimental1, payload);
    const Dissection dissection = netsim::dissect_frame(frame);
    const DissectionNode* data = find_node(dissection.nodes, "Data (46 bytes)");
    REQUIRE(data != nullptr);
    CHECK(data->depth == 0);
    CHECK(data->offset == 14);
    CHECK(uncovered_bytes(dissection.nodes, frame.size()) == std::string{});
    CHECK(dissection.summary ==
          summary_of("0x88b5", "00:00:5e:00:53:01", "00:00:5e:00:53:02", "Ethernet II"));
}

TEST_CASE("nodes read as Wireshark's lines", "[dissect]") {
    const Dissection dissection = netsim::dissect_frame(echo_frame(false));
    const std::span<const DissectionNode> nodes = dissection.nodes;
    CHECK(netsim::node_text(nodes[0]) ==
          "Ethernet II, Src: 00:00:5e:00:53:01, Dst: 00:00:5e:00:53:02");
    CHECK(netsim::node_text(nodes[5]) == "0100 .... = Version: 4");
    CHECK(netsim::node_text(nodes[17]) == "Time to Live: 64");
    CHECK(netsim::node_text(nodes[22]) == "Internet Control Message Protocol");
}

TEST_CASE("every frame of a real Linux ping is dissected without problems", "[dissect][linux]") {
    // NETSIM_TEST_DATA_DIR is tests/data, set in tests/CMakeLists.txt.
    const std::ifstream file{NETSIM_TEST_DATA_DIR "/captures/ping-linux.pcap", std::ios::binary};
    std::ostringstream text;
    text << file.rdbuf();
    const std::string contents = text.str();
    const std::vector<std::uint8_t> bytes{contents.begin(), contents.end()};
    const netsim::Result<netsim::PcapCapture> capture = netsim::read_pcap(bytes);
    REQUIRE(capture.has_value());
    REQUIRE(!capture.value().records.empty());
    for (const netsim::PcapRecord& record : capture.value().records) {
        const Dissection dissection = netsim::dissect_frame(record.data);
        INFO(dissection.summary.info);
        CHECK(problem_count(dissection.nodes) == 0);
        CHECK(uncovered_bytes(dissection.nodes, record.data.size()) == std::string{});
        CHECK(!dissection.summary.info.ends_with("[Malformed Packet]"));
    }
}

// --- ICMP errors ---------------------------------------------------------------------

namespace {

// An ICMP error from B back to A about `original` (an IPv4 packet), as a
// router or B itself would send it: TOS 0xc0, TTL 64.
std::vector<std::uint8_t> error_frame(std::uint8_t type, std::uint8_t code,
                                      std::span<const std::uint8_t> original) {
    netsim::IcmpError error;
    error.type = type;
    error.code = code;
    error.quoted = original;
    const std::vector<std::uint8_t> icmp = netsim::build_icmp_error(error);
    netsim::Ipv4Header header;
    header.dscp_ecn = 0xC0;
    header.identification = 0x0007;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = IpB;
    header.destination = IpA;
    const std::vector<std::uint8_t> packet = netsim::build_ipv4_packet(header, icmp).value();
    return ethernet_frame(MacA, MacB, netsim::EtherTypeIpv4, packet);
}

// The IPv4 packet in an echo frame: everything after the Ethernet header.
std::vector<std::uint8_t> packet_of(const std::vector<std::uint8_t>& frame) {
    return {frame.begin() + static_cast<std::ptrdiff_t>(netsim::EthernetHeaderSize), frame.end()};
}

std::size_t index_of(std::span<const DissectionNode> nodes, std::uint32_t depth,
                     std::string_view label) {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].depth == depth && nodes[i].label == label) {
            return i;
        }
    }
    return nodes.size();
}

} // namespace

TEST_CASE("a time exceeded shows the packet it quotes, nested", "[dissect][icmp]") {
    const std::vector<std::uint8_t> request = packet_of(echo_frame(false));
    const std::vector<std::uint8_t> frame =
        error_frame(netsim::IcmpTypeTimeExceeded, netsim::IcmpCodeTtlExceeded, request);
    // 14 + 20 + 8 + 84: the whole request is quoted.
    REQUIRE(frame.size() == 126);
    const Dissection dissection = netsim::dissect_frame(frame);
    const std::span<const DissectionNode> nodes = dissection.nodes;

    CHECK(dissection.summary ==
          summary_of("ICMP", "192.0.2.2", "192.0.2.1",
                     "Time-to-live exceeded (Time to live exceeded in transit)"));
    CHECK(problem_count(nodes) == 0);
    CHECK(uncovered_bytes(nodes, frame.size()) == std::string{});

    const std::size_t icmp = index_of(nodes, 0, "Internet Control Message Protocol");
    REQUIRE(icmp + 25 < nodes.size());
    // The ICMP layer's own fields, then the quoted IPv4 header and its ICMP
    // echo one level deeper, as Wireshark nests them.
    struct Line {
        std::uint32_t depth;
        std::string_view label;
        std::string_view value; // empty: not checked
        std::size_t offset;
    };
    constexpr std::array Expected{
        Line{0, "Internet Control Message Protocol", "", 34},
        Line{1, "Type", "11 (Time-to-live exceeded)", 34},
        Line{1, "Code", "0 (Time to live exceeded in transit)", 35},
        Line{1, "Checksum", "", 36},
        Line{1, "Unused", "00000000", 38},
        Line{1, "Internet Protocol Version 4", "Src: 192.0.2.1, Dst: 192.0.2.2", 42},
        Line{2, "Version", "4", 42},
        Line{2, "Header Length", "20 bytes (5)", 42},
        Line{2, "Differentiated Services Field", "", 43},
        Line{3, "Differentiated Services Codepoint", "", 43},
        Line{3, "Explicit Congestion Notification", "", 43},
        Line{2, "Total Length", "84", 44},
        Line{2, "Identification", "0x1c46 (7238)", 46},
        Line{2, "Flags", "0x2, Don't fragment", 48},
        Line{3, "Reserved bit", "Not set", 48},
        Line{3, "Don't fragment", "Set", 48},
        Line{3, "More fragments", "Not set", 48},
        Line{2, "Fragment Offset", "0", 48},
        Line{2, "Time to Live", "64", 50},
        Line{2, "Protocol", "ICMP (1)", 51},
        Line{2, "Header Checksum", "", 52},
        Line{2, "Source Address", "192.0.2.1", 54},
        Line{2, "Destination Address", "192.0.2.2", 58},
        Line{1, "Internet Control Message Protocol", "", 62},
        Line{2, "Type", "8 (Echo (ping) request)", 62},
        Line{2, "Code", "0", 63},
    };
    for (std::size_t i = 0; i < Expected.size(); ++i) {
        const DissectionNode& node = nodes[icmp + i];
        INFO("node " << icmp + i << ": " << node.label);
        CHECK(node.depth == Expected[i].depth);
        CHECK(node.label == Expected[i].label);
        CHECK(node.offset == Expected[i].offset);
        if (!Expected[i].value.empty()) {
            CHECK(node.value == Expected[i].value);
        }
    }
    // The quoted IP header checksum is checked; the quoted ICMP checksum is
    // not, as in Wireshark.
    CHECK(nodes[icmp + 20].value.ends_with("[correct]"));
    const std::size_t inner_checksum = index_of(nodes, 2, "Checksum");
    REQUIRE(inner_checksum < nodes.size());
    CHECK(nodes[inner_checksum].value.ends_with("[unverified]"));
    const DissectionNode* sequence = find_node(nodes, "Sequence Number");
    REQUIRE(sequence != nullptr);
    CHECK(sequence->depth == 2);
    CHECK(sequence->value == "1 (0x0001)");
    // The frame's own IPv4 header shows the TOS of an ICMP error.
    const DissectionNode* services = find_node(nodes, "Differentiated Services Field");
    REQUIRE(services != nullptr);
    CHECK(services->value == "0xc0 (DSCP: CS6, ECN: Not-ECT)");
}

TEST_CASE("an error quoting 548 of 1500 bytes is not malformed", "[dissect][icmp]") {
    // A 1500-byte packet from A to B; its quote is cut on purpose.
    netsim::Ipv4Header header;
    header.protocol = netsim::Ipv4ProtocolUdp;
    header.source = IpA;
    header.destination = IpB;
    const std::vector<std::uint8_t> payload(1480, 0xAB);
    const std::vector<std::uint8_t> big = netsim::build_ipv4_packet(header, payload).value();
    const std::vector<std::uint8_t> frame =
        error_frame(netsim::IcmpTypeDestinationUnreachable, netsim::IcmpCodeHostUnreachable, big);
    REQUIRE(frame.size() == 14 + 576);

    const Dissection dissection = netsim::dissect_frame(frame);
    CHECK(dissection.summary.info == "Destination unreachable (Host unreachable)");
    CHECK(problem_count(dissection.nodes) == 0);
    CHECK(uncovered_bytes(dissection.nodes, frame.size()) == std::string{});
    // The quoted header still says 1500.
    const std::size_t quoted = index_of(dissection.nodes, 2, "Total Length");
    REQUIRE(quoted < dissection.nodes.size());
    CHECK(dissection.nodes[quoted].value == "1500");
}

TEST_CASE("destination unreachable codes are named as in Wireshark", "[dissect][icmp]") {
    const std::vector<std::uint8_t> request = packet_of(echo_frame(false));
    const std::array<std::string_view, 4> names{
        "Network unreachable",
        "Host unreachable",
        "Protocol unreachable",
        "Port unreachable",
    };
    for (std::size_t code = 0; code < names.size(); ++code) {
        const Dissection dissection = netsim::dissect_frame(error_frame(
            netsim::IcmpTypeDestinationUnreachable, static_cast<std::uint8_t>(code), request));
        CHECK(dissection.summary.info ==
              "Destination unreachable (" + std::string{names[code]} + ")");
    }
}
