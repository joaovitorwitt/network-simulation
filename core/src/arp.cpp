#include <netsim/arp.hpp>
#include <netsim/bytes.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

constexpr auto ArpHardwareLength = static_cast<std::uint8_t>(MacAddressSize);
constexpr auto ArpProtocolLength = static_cast<std::uint8_t>(Ipv4AddressSize);

Error wrong_field(const char* field, unsigned found, unsigned expected) {
    std::string message = "ARP " + std::string{field} + " is " + std::to_string(found) +
                          ", expected " + std::to_string(expected);
    return Error{std::move(message)};
}

void write_mac(ByteWriter& writer, const MacAddress& address) {
    writer.write_bytes(address.bytes);
}

// The reader was checked to hold 28 bytes, so the reads below cannot fail. The
// size check is done first because it gives a clearer error than "read past
// the end"; the reads still return Results, which must be checked anyway.
Result<MacAddress> read_mac(ByteReader& reader) {
    Result<std::span<const std::uint8_t>> run = reader.read_bytes(MacAddressSize);
    if (!run) {
        return run.error();
    }
    MacAddress address;
    std::ranges::copy(run.value(), address.bytes.begin());
    return address;
}

Result<Ipv4Address> read_ipv4(ByteReader& reader) {
    Result<std::uint32_t> value = reader.read_u32();
    if (!value) {
        return value.error();
    }
    return Ipv4Address{value.value()};
}

} // namespace

std::vector<std::uint8_t> build_arp_packet(const ArpPacket& packet) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(ArpPacketSize);
    ByteWriter writer{bytes};
    writer.write_u16(ArpHardwareTypeEthernet);
    writer.write_u16(EtherTypeIpv4); // ARP reuses the EtherType numbers for protocols
    writer.write_u8(ArpHardwareLength);
    writer.write_u8(ArpProtocolLength);
    writer.write_u16(packet.operation);
    write_mac(writer, packet.sender_mac);
    writer.write_u32(packet.sender_ip.value);
    write_mac(writer, packet.target_mac);
    writer.write_u32(packet.target_ip.value);
    return bytes;
}

Result<ArpPacket> parse_arp_packet(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < ArpPacketSize) {
        std::string message =
            "ARP packet of " + std::to_string(bytes.size()) + " bytes is shorter than 28";
        return Error{std::move(message)};
    }

    ByteReader reader{bytes};
    Result<std::uint16_t> hardware_type = reader.read_u16();
    Result<std::uint16_t> protocol_type = reader.read_u16();
    Result<std::uint8_t> hardware_length = reader.read_u8();
    Result<std::uint8_t> protocol_length = reader.read_u8();
    Result<std::uint16_t> operation = reader.read_u16();
    if (!hardware_type || !protocol_type || !hardware_length || !protocol_length || !operation) {
        return Error{"ARP header could not be read"};
    }
    if (hardware_type.value() != ArpHardwareTypeEthernet) {
        return wrong_field("hardware type", hardware_type.value(), ArpHardwareTypeEthernet);
    }
    if (protocol_type.value() != EtherTypeIpv4) {
        return wrong_field("protocol type", protocol_type.value(), EtherTypeIpv4);
    }
    if (hardware_length.value() != ArpHardwareLength) {
        return wrong_field("hardware address length", hardware_length.value(), ArpHardwareLength);
    }
    if (protocol_length.value() != ArpProtocolLength) {
        return wrong_field("protocol address length", protocol_length.value(), ArpProtocolLength);
    }

    Result<MacAddress> sender_mac = read_mac(reader);
    Result<Ipv4Address> sender_ip = read_ipv4(reader);
    Result<MacAddress> target_mac = read_mac(reader);
    Result<Ipv4Address> target_ip = read_ipv4(reader);
    if (!sender_mac || !sender_ip || !target_mac || !target_ip) {
        return Error{"ARP addresses could not be read"};
    }

    ArpPacket packet;
    packet.operation = operation.value();
    packet.sender_mac = sender_mac.value();
    packet.sender_ip = sender_ip.value();
    packet.target_mac = target_mac.value();
    packet.target_ip = target_ip.value();
    return packet;
}

} // namespace netsim
