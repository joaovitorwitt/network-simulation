#include <netsim/ethernet.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/packet_trace.hpp>
#include <netsim/result.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace netsim {

namespace {

PacketId id_of(const Ipv4Header& header) {
    return PacketId{
        .source = header.source,
        .destination = header.destination,
        .protocol = header.protocol,
        .identification = header.identification,
    };
}

} // namespace

std::optional<ReceivedIpv4Header> frame_ipv4_header(std::span<const std::uint8_t> frame) {
    const Result<EthernetFrame> ethernet = parse_ethernet_frame(frame);
    if (!ethernet || (ethernet.value().header.ether_type != EtherTypeIpv4)) {
        return std::nullopt;
    }
    const Result<ReceivedIpv4Header> header = read_ipv4_header(ethernet.value().payload);
    if (!header) {
        return std::nullopt;
    }
    return header.value();
}

std::optional<PacketId> packet_id(std::span<const std::uint8_t> frame) {
    const std::optional<ReceivedIpv4Header> header = frame_ipv4_header(frame);
    if (!header) {
        return std::nullopt;
    }
    return id_of(header->header);
}

std::optional<PacketId> quoted_packet_id(std::span<const std::uint8_t> frame) {
    const Result<EthernetFrame> ethernet = parse_ethernet_frame(frame);
    if (!ethernet || (ethernet.value().header.ether_type != EtherTypeIpv4)) {
        return std::nullopt;
    }
    const Result<Ipv4Packet> packet = parse_ipv4_packet(ethernet.value().payload);
    if (!packet || (packet.value().received.header.protocol != Ipv4ProtocolIcmp)) {
        return std::nullopt;
    }
    const Result<IcmpMessage> message = parse_icmp_message(packet.value().payload);
    if (!message || !is_icmp_error_type(message.value().type)) {
        return std::nullopt;
    }
    const Result<IcmpError> error = parse_icmp_error(message.value());
    if (!error) {
        return std::nullopt;
    }
    const Result<QuotedPacket> quoted = read_quoted_packet(error.value().quoted);
    if (!quoted) {
        return std::nullopt;
    }
    return id_of(quoted.value().header.header);
}

std::vector<std::size_t> find_packet(std::span<const Transmission> record, const PacketId& id,
                                     std::size_t first) {
    std::vector<std::size_t> found;
    for (std::size_t i = first; i < record.size(); ++i) {
        if (packet_id(record[i].frame) == id) {
            found.push_back(i);
        }
    }
    return found;
}

std::vector<std::size_t> find_errors_about(std::span<const Transmission> record, const PacketId& id,
                                           std::size_t first) {
    std::vector<std::size_t> found;
    for (std::size_t i = first; i < record.size(); ++i) {
        if (quoted_packet_id(record[i].frame) == id) {
            found.push_back(i);
        }
    }
    return found;
}

} // namespace netsim
