#include <netsim/bytes.hpp>
#include <netsim/ethernet.hpp>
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

Error type_too_small(std::uint16_t type) {
    std::string message = "type field " + std::to_string(type) +
                          " is below 0x0600: an 802.3 length or undefined, not an EtherType";
    return Error{std::move(message)};
}

// Copies six bytes from the reader into a MacAddress, one by one.
Result<MacAddress> read_mac(ByteReader& reader) {
    Result<std::span<const std::uint8_t>> run = reader.read_bytes(MacAddressSize);
    if (!run) {
        return run.error();
    }
    MacAddress address;
    std::ranges::copy(run.value(), address.bytes.begin());
    return address;
}

} // namespace

Result<std::vector<std::uint8_t>> build_ethernet_frame(const EthernetHeader& header,
                                                       std::span<const std::uint8_t> payload) {
    if (payload.size() > EthernetMaxPayloadSize) {
        std::string message = "payload of " + std::to_string(payload.size()) +
                              " bytes is longer than the Ethernet maximum of 1500";
        return Error{std::move(message)};
    }
    if (header.ether_type < EtherTypeMinimum) {
        return type_too_small(header.ether_type);
    }

    std::vector<std::uint8_t> frame;
    frame.reserve(EthernetHeaderSize + std::max(payload.size(), EthernetMinPayloadSize));
    ByteWriter writer{frame};
    writer.write_bytes(header.destination.bytes);
    writer.write_bytes(header.source.bytes);
    writer.write_u16(header.ether_type);
    writer.write_bytes(payload);
    // RFC 894: a payload shorter than 46 bytes is followed by zeros.
    if (frame.size() < EthernetMinFrameSize) {
        frame.resize(EthernetMinFrameSize, 0);
    }
    return frame;
}

Result<EthernetFrame> parse_ethernet_frame(std::span<const std::uint8_t> frame) {
    if (frame.size() < EthernetHeaderSize) {
        std::string message = "frame of " + std::to_string(frame.size()) +
                              " bytes is shorter than the 14-byte Ethernet header";
        return Error{std::move(message)};
    }

    // The size was checked above, so these reads cannot fail; they are still
    // checked, because a Result must never be read without checking it.
    ByteReader reader{frame};
    Result<MacAddress> destination = read_mac(reader);
    if (!destination) {
        return destination.error();
    }
    Result<MacAddress> source = read_mac(reader);
    if (!source) {
        return source.error();
    }
    Result<std::uint16_t> type = reader.read_u16();
    if (!type) {
        return type.error();
    }
    if (type.value() < EtherTypeMinimum) {
        return type_too_small(type.value());
    }

    EthernetFrame parsed;
    parsed.header.destination = destination.value();
    parsed.header.source = source.value();
    parsed.header.ether_type = type.value();
    parsed.payload = frame.subspan(reader.offset()); // everything left, padding included
    return parsed;
}

} // namespace netsim
