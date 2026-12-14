// Our bytes compared with a real Linux network stack (ADR-0008): a ping between
// two Linux hosts, captured by tools/capture/ping.sh into tests/data/captures/.
//
//     Rewriting  every captured frame, parsed and written again with our
//                functions, gives the same bytes (apart from padding)
//     Sequence   the same ping, simulated, sends the same messages in the same
//                order, with the same addresses, TTL, length, flags and
//                sequence numbers
//     Rules      what changes on every run (IP identification, ICMP
//                identifier, timestamps, the checksums over them) is not
//                compared by value: each capture must follow the same rules
//
// Differences we keep on purpose are listed by name here and in ADR-0012; any
// other one fails the test.

#include <netsim/arp.hpp>
#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using netsim::ArpPacket;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::Error;
using netsim::EthernetFrame;
using netsim::EthernetHeader;
using netsim::IcmpEcho;
using netsim::IcmpMessage;
using netsim::Ipv4Address;
using netsim::Ipv4Packet;
using netsim::MacAddress;
using netsim::PcapCapture;
using netsim::PcapRecord;
using netsim::Result;
using netsim::SimTime;

namespace {

// The addresses tools/capture/ping.sh gives its two namespaces.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr Ipv4Address IpA = netsim::make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpB = netsim::make_ipv4_address(192, 0, 2, 2);

// NETSIM_TEST_DATA_DIR is tests/data, set in tests/CMakeLists.txt.
const char* const LinuxPingCapture = NETSIM_TEST_DATA_DIR "/captures/ping-linux.pcap";

std::vector<std::uint8_t> read_file(const std::string& path) {
    const std::ifstream file{path, std::ios::binary};
    std::ostringstream text;
    text << file.rdbuf();
    const std::string bytes = text.str();
    return {bytes.begin(), bytes.end()};
}

Result<PcapCapture> linux_capture() {
    const std::vector<std::uint8_t> bytes = read_file(LinuxPingCapture);
    if (bytes.empty()) {
        std::string message = "cannot read ";
        message += LinuxPingCapture;
        return Error{message};
    }
    return netsim::read_pcap(bytes);
}

DeviceConfig host(std::uint32_t id, MacAddress mac, Ipv4Address ip) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = netsim::DeviceKind::Host;
    device.name = id == 1 ? "a" : "b";
    device.interfaces.push_back({"eth0", mac, netsim::Ipv4Prefix{ip, 24}});
    return device;
}

// The scenario of tools/capture/ping.sh, simulated: A pings B 4 times.
// Empty if the simulation refuses it.
std::vector<PcapRecord> simulated_capture() {
    netsim::NetworkConfig config;
    config.devices.push_back(host(1, MacA, IpA));
    config.devices.push_back(host(2, MacB, IpB));
    netsim::LinkConfig link;
    link.id = netsim::LinkId{1};
    link.a = {DeviceId{1}, 0};
    link.b = {DeviceId{2}, 0};
    config.links.push_back(link);

    Result<netsim::Simulation> created = netsim::create_simulation(config);
    if (!created) {
        return {};
    }
    netsim::Simulation& sim = created.value();
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = IpB;
    if (!netsim::schedule_command(sim, 0, ping)) {
        return {};
    }
    netsim::advance_until(sim, 20 * netsim::Second, 1'000'000);
    return netsim::capture_all_links(netsim::transmissions(sim));
}

// Parses a frame down to ARP or ICMP echo and writes it again with our
// functions.
Result<std::vector<std::uint8_t>> rewrite(std::span<const std::uint8_t> bytes) {
    const Result<EthernetFrame> frame = netsim::parse_ethernet_frame(bytes);
    if (!frame) {
        return frame.error();
    }
    const EthernetHeader& header = frame.value().header;
    if (header.ether_type == netsim::EtherTypeArp) {
        const Result<ArpPacket> arp = netsim::parse_arp_packet(frame.value().payload);
        if (!arp) {
            return arp.error();
        }
        return netsim::build_ethernet_frame(header, netsim::build_arp_packet(arp.value()));
    }
    if (header.ether_type != netsim::EtherTypeIpv4) {
        return Error{"neither ARP nor IPv4"};
    }
    const Result<Ipv4Packet> packet = netsim::parse_ipv4_packet(frame.value().payload);
    if (!packet) {
        return packet.error();
    }
    const Result<IcmpMessage> message = netsim::parse_icmp_message(packet.value().payload);
    if (!message) {
        return message.error();
    }
    const Result<IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
    if (!echo) {
        return echo.error();
    }
    const std::vector<std::uint8_t> icmp = netsim::build_icmp_echo(echo.value());
    const Result<std::vector<std::uint8_t>> ip =
        netsim::build_ipv4_packet(packet.value().received.header, icmp);
    if (!ip) {
        return ip.error();
    }
    return netsim::build_ethernet_frame(header, ip.value());
}

std::string describe_arp(std::span<const std::uint8_t> payload) {
    const Result<ArpPacket> parsed = netsim::parse_arp_packet(payload);
    if (!parsed) {
        return parsed.error().message;
    }
    const ArpPacket& arp = parsed.value();
    std::string text = "ARP ";
    text += arp.operation == netsim::ArpOperationRequest ? "request " : "reply ";
    text += netsim::to_string(arp.sender_mac);
    text += ' ';
    text += netsim::to_string(arp.sender_ip);
    text += " -> ";
    text += netsim::to_string(arp.target_mac);
    text += ' ';
    text += netsim::to_string(arp.target_ip);
    return text;
}

std::string describe_ipv4(std::span<const std::uint8_t> payload) {
    const Result<Ipv4Packet> packet = netsim::parse_ipv4_packet(payload);
    if (!packet) {
        return packet.error().message;
    }
    const netsim::ReceivedIpv4Header& received = packet.value().received;
    const netsim::Ipv4Header& header = received.header;
    std::string text = "IPv4 ";
    text += netsim::to_string(header.source);
    text += " > ";
    text += netsim::to_string(header.destination);
    text += " tos ";
    text += std::to_string(header.dscp_ecn);
    text += " ttl ";
    text += std::to_string(header.ttl);
    text += " length ";
    text += std::to_string(received.total_length);
    text += header.dont_fragment ? " DF" : "";
    text += header.more_fragments ? " MF" : "";
    text += " offset ";
    text += std::to_string(header.fragment_offset);
    if (header.protocol != netsim::Ipv4ProtocolIcmp) {
        text += " protocol ";
        text += std::to_string(header.protocol);
        return text;
    }
    const Result<IcmpMessage> message = netsim::parse_icmp_message(packet.value().payload);
    if (!message) {
        return message.error().message;
    }
    const Result<IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
    if (!echo) {
        return echo.error().message;
    }
    text += echo.value().is_reply ? " ICMP echo reply" : " ICMP echo request";
    text += " sequence ";
    text += std::to_string(echo.value().sequence);
    text += " data ";
    text += std::to_string(echo.value().data.size());
    return text;
}

// One line per frame with every field the sequence test compares: no
// identification, identifier, timestamp or checksum, which differ on every run.
std::string describe(const PcapRecord& record) {
    const Result<EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
    if (!frame) {
        return frame.error().message;
    }
    const EthernetHeader& header = frame.value().header;
    std::string text = netsim::to_string(header.source);
    text += " > ";
    text += netsim::to_string(header.destination);
    text += ' ';
    if (header.ether_type == netsim::EtherTypeArp) {
        text += describe_arp(frame.value().payload);
    } else if (header.ether_type == netsim::EtherTypeIpv4) {
        text += describe_ipv4(frame.value().payload);
    } else {
        text += "type ";
        text += std::to_string(header.ether_type);
    }
    return text;
}

bool is_arp(const PcapRecord& record, std::uint16_t operation, bool broadcast) {
    const Result<EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
    if (!frame || frame.value().header.ether_type != netsim::EtherTypeArp) {
        return false;
    }
    const Result<ArpPacket> arp = netsim::parse_arp_packet(frame.value().payload);
    return arp && arp.value().operation == operation &&
           netsim::is_broadcast(frame.value().header.destination) == broadcast;
}

// Known difference (ADR-0012): a few seconds after the ping, Linux checks that
// a neighbor it learned is still there, with an ARP request sent to its MAC
// address (not broadcast), which the neighbor answers. Our ARP entries simply
// expire after 60 seconds. Removes each such request and the reply right after
// it; returns how many pairs it removed.
std::size_t remove_unicast_arp_rechecks(std::vector<PcapRecord>& records) {
    std::size_t removed = 0;
    std::size_t i = 0;
    while (i < records.size()) {
        const bool recheck = is_arp(records[i], netsim::ArpOperationRequest, false) &&
                             i + 1 < records.size() &&
                             is_arp(records[i + 1], netsim::ArpOperationReply, false);
        if (recheck) {
            const auto first = records.begin() + static_cast<std::ptrdiff_t>(i);
            records.erase(first, first + 2);
            ++removed;
        } else {
            ++i;
        }
    }
    return removed;
}

std::uint64_t little_endian_u64(std::span<const std::uint8_t> bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        value |= std::uint64_t{bytes[i]} << (8 * i);
    }
    return value;
}

// What a ping capture must hold whatever its random values: valid checksums,
// one ICMP identifier, no IP identification repeated by a sender, data in
// ping's pattern with a timestamp that is the sending time, requests one second
// apart, and replies that echo their request's data. Returns the problems
// found, one per line; empty when there is none.
// NOLINTNEXTLINE(readability-function-cognitive-complexity): one list of rules
std::string rule_problems(std::span<const PcapRecord> records) {
    std::string problems;
    std::optional<std::uint16_t> identifier;
    std::set<std::pair<std::uint32_t, std::uint16_t>> identifications; // (source, id)
    std::map<std::uint16_t, std::vector<std::uint8_t>> request_data;   // by sequence
    std::optional<SimTime> previous_timestamp;
    SimTime previous_time = 0;

    for (std::size_t i = 0; i < records.size(); ++i) {
        const PcapRecord& record = records[i];
        const std::string frame_name = "frame " + std::to_string(i + 1) + ": ";
        if (record.time < previous_time) {
            problems += frame_name + "earlier than the frame before\n";
        }
        previous_time = record.time;

        const Result<EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
        if (!frame || frame.value().header.ether_type != netsim::EtherTypeIpv4) {
            continue;
        }
        // Checks the IPv4 header checksum.
        const Result<Ipv4Packet> packet = netsim::parse_ipv4_packet(frame.value().payload);
        if (!packet) {
            problems += frame_name + packet.error().message + '\n';
            continue;
        }
        const netsim::Ipv4Header& header = packet.value().received.header;
        if (!identifications.emplace(header.source.value, header.identification).second) {
            problems += frame_name + "IP identification repeated\n";
        }
        // Checks the ICMP checksum.
        const Result<IcmpMessage> message = netsim::parse_icmp_message(packet.value().payload);
        if (!message) {
            problems += frame_name + message.error().message + '\n';
            continue;
        }
        const Result<IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
        if (!echo) {
            problems += frame_name + echo.error().message + '\n';
            continue;
        }
        if (!identifier.has_value()) {
            identifier = echo.value().identifier;
        } else if (*identifier != echo.value().identifier) {
            problems += frame_name + "another ICMP identifier\n";
        }

        const std::vector<std::uint8_t> data{echo.value().data.begin(), echo.value().data.end()};
        if (echo.value().is_reply) {
            const auto request = request_data.find(echo.value().sequence);
            if (request == request_data.end()) {
                problems += frame_name + "reply before its request\n";
            } else if (request->second != data) {
                problems += frame_name + "reply data differs from its request's\n";
            }
            continue;
        }

        request_data[echo.value().sequence] = data;
        if (data.size() < netsim::PingTimestampSize) {
            problems += frame_name + "no timestamp\n";
            continue;
        }
        const std::vector<std::uint8_t> pattern = netsim::ping_data(data.size(), 0);
        if (!std::equal(data.begin() + netsim::PingTimestampSize, data.end(),
                        pattern.begin() + netsim::PingTimestampSize)) {
            problems += frame_name + "data does not follow ping's pattern\n";
        }
        const std::span<const std::uint8_t> bytes{data};
        const std::uint64_t seconds = little_endian_u64(bytes.first(8));
        const std::uint64_t microseconds = little_endian_u64(bytes.subspan(8, 8));
        if (microseconds >= 1'000'000) {
            problems += frame_name + "timestamp has too many microseconds\n";
        }
        const SimTime timestamp =
            (seconds * netsim::Second) + (microseconds * netsim::Microsecond);
        if (record.time < timestamp || record.time - timestamp >= netsim::Second) {
            problems += frame_name + "timestamp is not when the request was sent\n";
        }
        // Linux's ping sleeps one second between requests, then takes a little
        // longer to wake up and send.
        if (previous_timestamp.has_value()) {
            const SimTime gap = timestamp - *previous_timestamp;
            if (timestamp < *previous_timestamp || gap < netsim::Second ||
                gap >= netsim::Second + (100 * netsim::Millisecond)) {
                problems += frame_name + "not one second after the request before\n";
            }
        }
        previous_timestamp = timestamp;
    }
    return problems;
}

} // namespace

TEST_CASE("Linux ping: every captured frame is written again byte for byte", "[linux]") {
    const Result<PcapCapture> capture = linux_capture();
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    const std::vector<PcapRecord>& records = capture.value().records;
    REQUIRE(!records.empty());

    for (std::size_t i = 0; i < records.size(); ++i) {
        INFO("frame " << i + 1 << ": " << describe(records[i]));
        const Result<std::vector<std::uint8_t>> rewritten = rewrite(records[i].data);
        INFO((rewritten ? "" : rewritten.error().message));
        REQUIRE(rewritten.has_value());
        const std::vector<std::uint8_t>& ours = rewritten.value();
        const std::vector<std::uint8_t>& real = records[i].data;

        // A veth pair does not pad: ARP frames are 42 bytes there, 60 here.
        REQUIRE(ours.size() >= real.size());
        CHECK(std::equal(real.begin(), real.end(), ours.begin()));
        if (ours.size() > real.size()) {
            CHECK(ours.size() == netsim::EthernetMinFrameSize);
            CHECK(std::all_of(ours.begin() + static_cast<std::ptrdiff_t>(real.size()), ours.end(),
                              [](std::uint8_t byte) { return byte == 0; }));
        }
    }
}

TEST_CASE("Linux ping: the simulation sends the same messages in the same order", "[linux]") {
    const Result<PcapCapture> capture = linux_capture();
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    std::vector<PcapRecord> real = capture.value().records;
    const std::vector<PcapRecord> ours = simulated_capture();
    REQUIRE(!ours.empty());

    // The only difference we keep (ADR-0012). Exactly one: if the capture is
    // made again and holds none, the test must be updated, not pass blindly.
    CHECK(remove_unicast_arp_rechecks(real) == 1);

    std::vector<std::string> real_messages;
    std::vector<std::string> our_messages;
    std::ranges::transform(real, std::back_inserter(real_messages), describe);
    std::ranges::transform(ours, std::back_inserter(our_messages), describe);
    for (std::size_t i = 0; i < std::max(real_messages.size(), our_messages.size()); ++i) {
        INFO("message " << i + 1);
        const std::string none = "(none)";
        CHECK((i < real_messages.size() ? real_messages[i] : none) ==
              (i < our_messages.size() ? our_messages[i] : none));
    }
}

TEST_CASE("Linux ping: values that change on every run follow the same rules", "[linux]") {
    const Result<PcapCapture> capture = linux_capture();
    INFO((capture ? "" : capture.error().message));
    REQUIRE(capture.has_value());
    CHECK(rule_problems(capture.value().records) == std::string{});

    const std::vector<PcapRecord> ours = simulated_capture();
    REQUIRE(!ours.empty());
    CHECK(rule_problems(ours) == std::string{});
}

TEST_CASE("Linux ping: the rules notice a reply whose data differs", "[linux]") {
    std::vector<PcapRecord> ours = simulated_capture();
    REQUIRE(!ours.empty());
    // The last frame is the fourth reply: change the last byte of its data and
    // fix the ICMP checksum, so that only the data rule can notice.
    PcapRecord& reply = ours.back();
    REQUIRE(describe(reply).find("echo reply sequence 4") != std::string::npos);
    reply.data.back() = static_cast<std::uint8_t>(reply.data.back() + 1);
    constexpr std::size_t IcmpOffset = netsim::EthernetHeaderSize + netsim::Ipv4HeaderSize;
    const std::span<std::uint8_t> icmp = std::span{reply.data}.subspan(IcmpOffset);
    netsim::store_u16(icmp, 2, 0);
    netsim::store_u16(icmp, 2, netsim::internet_checksum(icmp));

    CHECK(rule_problems(ours) == "frame 10: reply data differs from its request's\n");
}
