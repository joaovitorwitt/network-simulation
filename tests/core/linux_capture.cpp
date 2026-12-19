#include "linux_capture.hpp"

#include <netsim/arp.hpp>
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
using netsim::IcmpError;
using netsim::IcmpMessage;
using netsim::Ipv4Address;
using netsim::Ipv4Packet;
using netsim::MacAddress;
using netsim::PcapCapture;
using netsim::PcapRecord;
using netsim::Result;
using netsim::SimTime;

namespace linux_capture {

namespace {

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

std::string describe_header(const netsim::ReceivedIpv4Header& received) {
    const netsim::Ipv4Header& header = received.header;
    std::string text = netsim::to_string(header.source);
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
    return text;
}

// An error's type, code and quote: how much it quotes and the quoted header and
// echo, whose identification and identifier change on every run.
std::string describe_error(const IcmpError& error) {
    std::string text = " ICMP error type ";
    text += std::to_string(error.type);
    text += " code ";
    text += std::to_string(error.code);
    text += " quoting ";
    text += std::to_string(error.quoted.size());
    text += " bytes of ";
    const Result<netsim::QuotedPacket> quoted = netsim::read_quoted_packet(error.quoted);
    if (!quoted) {
        return text + quoted.error().message;
    }
    text += describe_header(quoted.value().header);
    if (const std::optional<netsim::QuotedEcho>& echo = quoted.value().echo) {
        text += echo->is_reply ? " echo reply" : " echo request";
        text += " sequence ";
        text += std::to_string(echo->sequence);
    }
    return text;
}

std::string describe_ipv4(std::span<const std::uint8_t> payload) {
    const Result<Ipv4Packet> packet = netsim::parse_ipv4_packet(payload);
    if (!packet) {
        return packet.error().message;
    }
    const netsim::Ipv4Header& header = packet.value().received.header;
    std::string text = "IPv4 ";
    text += describe_header(packet.value().received);
    if (header.protocol != netsim::Ipv4ProtocolIcmp) {
        text += " protocol ";
        text += std::to_string(header.protocol);
        return text;
    }
    const Result<IcmpMessage> message = netsim::parse_icmp_message(packet.value().payload);
    if (!message) {
        return message.error().message;
    }
    if (const Result<IcmpError> error = netsim::parse_icmp_error(message.value())) {
        return text + describe_error(error.value());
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

bool is_arp(const PcapRecord& record, std::uint16_t operation, bool broadcast) {
    const Result<EthernetFrame> frame = netsim::parse_ethernet_frame(record.data);
    if (!frame || frame.value().header.ether_type != netsim::EtherTypeArp) {
        return false;
    }
    const Result<ArpPacket> arp = netsim::parse_arp_packet(frame.value().payload);
    return arp && arp.value().operation == operation &&
           netsim::is_broadcast(frame.value().header.destination) == broadcast;
}

std::uint64_t little_endian_u64(std::span<const std::uint8_t> bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        value |= std::uint64_t{bytes[i]} << (8 * i);
    }
    return value;
}

} // namespace

std::vector<std::uint8_t> read_data_file(const std::string& name) {
    // NETSIM_TEST_DATA_DIR is tests/data, set in tests/CMakeLists.txt.
    const std::string path = std::string{NETSIM_TEST_DATA_DIR "/captures/"} + name;
    const std::ifstream file{path, std::ios::binary};
    std::ostringstream text;
    text << file.rdbuf();
    const std::string bytes = text.str();
    return {bytes.begin(), bytes.end()};
}

Result<PcapCapture> read_capture(const std::string& name) {
    const std::vector<std::uint8_t> bytes = read_data_file(name);
    if (bytes.empty()) {
        return Error{"cannot read tests/data/captures/" + name};
    }
    return netsim::read_pcap(bytes);
}

DeviceConfig host(std::uint32_t id, std::string name, MacAddress mac, Ipv4Address ip) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = netsim::DeviceKind::Host;
    device.name = std::move(name);
    device.interfaces.push_back({"eth0", mac, netsim::Ipv4Prefix{ip, 24}});
    return device;
}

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
    std::vector<std::uint8_t> icmp;
    if (const Result<IcmpError> error = netsim::parse_icmp_error(message.value())) {
        icmp = netsim::build_icmp_error(error.value());
    } else {
        const Result<IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
        if (!echo) {
            return echo.error();
        }
        icmp = netsim::build_icmp_echo(echo.value());
    }
    const Result<std::vector<std::uint8_t>> ip =
        netsim::build_ipv4_packet(packet.value().received.header, icmp);
    if (!ip) {
        return ip.error();
    }
    return netsim::build_ethernet_frame(header, ip.value());
}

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

std::vector<std::string> describe_all(std::span<const PcapRecord> records) {
    std::vector<std::string> lines;
    std::ranges::transform(records, std::back_inserter(lines), describe);
    return lines;
}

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
        const SimTime timestamp = (seconds * netsim::Second) + (microseconds * netsim::Microsecond);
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

} // namespace linux_capture
