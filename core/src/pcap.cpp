#include <netsim/assert.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

// --- Little-endian numbers ---------------------------------------------------
//
// bytes.hpp only does network byte order (big-endian), which is right for the
// packets but not for the pcap headers we write. Same idea, other order: the
// least significant byte first, built with shifts, never by copying memory.

void append_u16_le(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(unsigned{value} >> 8U));
}

void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(value >> 24U));
}

// The bytes at offset, in the file's byte order. The caller has checked that
// they are there.
std::uint32_t load_u32(std::span<const std::uint8_t> bytes, std::size_t offset,
                       bool little_endian) {
    NETSIM_CORE_ASSERT(offset + 4 <= bytes.size(), "pcap: read past the end");
    const std::uint32_t b0 = bytes[offset];
    const std::uint32_t b1 = bytes[offset + 1];
    const std::uint32_t b2 = bytes[offset + 2];
    const std::uint32_t b3 = bytes[offset + 3];
    if (little_endian) {
        return b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
    }
    return (b0 << 24U) | (b1 << 16U) | (b2 << 8U) | b3;
}

std::uint16_t load_u16(std::span<const std::uint8_t> bytes, std::size_t offset,
                       bool little_endian) {
    NETSIM_CORE_ASSERT(offset + 2 <= bytes.size(), "pcap: read past the end");
    const unsigned b0 = bytes[offset];
    const unsigned b1 = bytes[offset + 1];
    const unsigned value = little_endian ? (b0 | (b1 << 8U)) : ((b0 << 8U) | b1);
    return static_cast<std::uint16_t>(value);
}

// --- Reading -----------------------------------------------------------------

Error fail(const std::string& reason) {
    return Error{"invalid pcap file: " + reason};
}

// Where each field of the file header sits.
constexpr std::size_t VersionMajorOffset = 4;
constexpr std::size_t VersionMinorOffset = 6;
constexpr std::size_t SnapshotLengthOffset = 16;
constexpr std::size_t LinkTypeOffset = 20;

constexpr std::uint32_t NanosecondsPerMicrosecond = 1000;

// The magic number read big-endian, as the bytes of a little-endian file look
// when read the wrong way round.
constexpr std::uint32_t swap_bytes(std::uint32_t value) {
    return ((value & 0xFFU) << 24U) | ((value & 0xFF00U) << 8U) | ((value >> 8U) & 0xFF00U) |
           (value >> 24U);
}

// --- Capturing -----------------------------------------------------------------

PcapRecord record_of(const Transmission& transmission) {
    PcapRecord record;
    record.time = transmission.start_time;
    record.original_length = static_cast<std::uint32_t>(transmission.frame.size());
    record.data = transmission.frame;
    return record;
}

// The delivered frames that pass the filter, in order of start time.
std::vector<PcapRecord> collect(std::span<const Transmission> record,
                                std::optional<LinkId> only_link) {
    std::vector<PcapRecord> records;
    for (const Transmission& transmission : record) {
        if (transmission.outcome != TransmissionOutcome::Delivered) {
            continue; // never reached the cable
        }
        if (only_link.has_value() && transmission.link != only_link) {
            continue;
        }
        records.push_back(record_of(transmission));
    }
    // The record is appended when frames start, so it is already in order;
    // sorting keeps that promise even if the record changes. Stable: frames
    // that start at the same instant keep the order of the record.
    std::ranges::stable_sort(records, {}, &PcapRecord::time);
    return records;
}

} // namespace

std::vector<PcapRecord> capture_link(std::span<const Transmission> record, LinkId link) {
    return collect(record, link);
}

std::vector<PcapRecord> capture_all_links(std::span<const Transmission> record) {
    return collect(record, std::nullopt);
}

std::vector<PcapRecord> capture_interface(std::span<const Transmission> record,
                                          const NetworkConfig& config, DeviceId device,
                                          std::uint32_t interface_index) {
    const LinkEndpoint here{device, interface_index};
    // The cable on this interface, and which way along it is "sent by us".
    // Validation allows at most one cable per interface.
    std::optional<LinkId> link;
    Direction sent = Direction::AToB;
    for (const LinkConfig& candidate : config.links) {
        if (candidate.a == here || candidate.b == here) {
            link = candidate.id;
            sent = candidate.a == here ? Direction::AToB : Direction::BToA;
            break;
        }
    }
    std::vector<PcapRecord> records;
    if (!link.has_value()) {
        return records;
    }
    for (const Transmission& transmission : record) {
        if (transmission.outcome != TransmissionOutcome::Delivered || transmission.link != link ||
            !transmission.arrival_time.has_value()) {
            continue;
        }
        PcapRecord captured = record_of(transmission);
        if (transmission.direction != sent) {
            captured.time = *transmission.arrival_time; // received: seen when it ends
        }
        records.push_back(std::move(captured));
    }
    // Sent and received frames interleave by their own clocks: a reply can
    // start before a long frame we receive has arrived. Stable, as above.
    std::ranges::stable_sort(records, {}, &PcapRecord::time);
    return records;
}

std::vector<std::uint8_t> write_pcap(std::span<const PcapRecord> records) {
    std::size_t size = PcapFileHeaderSize;
    for (const PcapRecord& record : records) {
        size += PcapRecordHeaderSize + record.data.size();
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(size);

    append_u32_le(bytes, PcapMagicNanoseconds);
    append_u16_le(bytes, PcapVersionMajor);
    append_u16_le(bytes, PcapVersionMinor);
    append_u32_le(bytes, 0); // reserved, once the time zone offset
    append_u32_le(bytes, 0); // reserved, once the timestamp accuracy
    append_u32_le(bytes, PcapSnapshotLength);
    append_u32_le(bytes, PcapLinkTypeEthernet);

    for (const PcapRecord& record : records) {
        NETSIM_CORE_ASSERT(record.time <= PcapMaxTime, "pcap: time after the year 2106");
        NETSIM_CORE_ASSERT(record.data.size() <= PcapSnapshotLength,
                           "pcap: record longer than the snapshot length");
        NETSIM_CORE_ASSERT(record.original_length >= record.data.size(),
                           "pcap: original length shorter than the data");
        append_u32_le(bytes, static_cast<std::uint32_t>(record.time / Second));
        append_u32_le(bytes, static_cast<std::uint32_t>(record.time % Second));
        append_u32_le(bytes, static_cast<std::uint32_t>(record.data.size()));
        append_u32_le(bytes, record.original_length);
        bytes.insert(bytes.end(), record.data.begin(), record.data.end());
    }
    return bytes;
}

Result<PcapCapture> read_pcap(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < PcapFileHeaderSize) {
        return fail(std::to_string(bytes.size()) + " bytes is shorter than the 24-byte header");
    }

    // Read the magic number as if the file were little-endian; if it comes out
    // with its bytes swapped, the file is big-endian.
    PcapCapture capture;
    const std::uint32_t magic = load_u32(bytes, 0, true);
    if (magic == PcapMagicNanoseconds || magic == PcapMagicMicroseconds) {
        capture.little_endian = true;
        capture.nanoseconds = magic == PcapMagicNanoseconds;
    } else if (magic == swap_bytes(PcapMagicNanoseconds) ||
               magic == swap_bytes(PcapMagicMicroseconds)) {
        capture.little_endian = false;
        capture.nanoseconds = magic == swap_bytes(PcapMagicNanoseconds);
    } else {
        return fail("unknown magic number");
    }
    const bool little = capture.little_endian;

    const std::uint16_t major = load_u16(bytes, VersionMajorOffset, little);
    if (major != PcapVersionMajor) {
        const std::uint16_t minor = load_u16(bytes, VersionMinorOffset, little);
        std::string text = "version " + std::to_string(major) + "." + std::to_string(minor);
        text += " is not 2.x";
        return fail(text);
    }
    capture.snapshot_length = load_u32(bytes, SnapshotLengthOffset, little);
    capture.link_type = load_u32(bytes, LinkTypeOffset, little);

    std::size_t offset = PcapFileHeaderSize;
    while (offset < bytes.size()) {
        const std::string which = "record " + std::to_string(capture.records.size() + 1);
        if (bytes.size() - offset < PcapRecordHeaderSize) {
            return fail(which + " has its header cut short");
        }
        const std::uint32_t seconds = load_u32(bytes, offset, little);
        const std::uint32_t fraction = load_u32(bytes, offset + 4, little);
        const std::uint32_t captured_length = load_u32(bytes, offset + 8, little);
        const std::uint32_t original_length = load_u32(bytes, offset + 12, little);
        offset += PcapRecordHeaderSize;

        // Checked before anything is allocated.
        if (captured_length > PcapMaxRecordLength) {
            std::string text = which + " claims " + std::to_string(captured_length);
            text += " bytes, more than the limit of " + std::to_string(PcapMaxRecordLength);
            return fail(text);
        }
        if (captured_length > bytes.size() - offset) {
            return fail(which + " has its data cut short");
        }

        PcapRecord record;
        // At most (2^32 - 1) s + (2^32 - 1) us: well inside 64 bits.
        const SimTime unit = capture.nanoseconds ? SimTime{1} : SimTime{NanosecondsPerMicrosecond};
        record.time = (SimTime{seconds} * Second) + (SimTime{fraction} * unit);
        record.original_length = original_length;
        const std::span<const std::uint8_t> data = bytes.subspan(offset, captured_length);
        record.data.assign(data.begin(), data.end());
        capture.records.push_back(std::move(record));
        offset += captured_length;
    }
    return capture;
}

} // namespace netsim
