#pragma once

// pcap capture files: the format tcpdump writes and Wireshark opens
// (draft-ietf-opsawg-pcap-04, sections 4 and 5). Opening our traffic in the
// real Wireshark is the strongest proof that the bytes are right (ADR-0008).
//
// The core only turns records into bytes and bytes into records; reading and
// writing files is the caller's job (ADR-0010).
//
//     std::vector<PcapRecord> records = capture_all_links(transmissions(sim));
//     std::vector<std::uint8_t> bytes = write_pcap(records);
//     // ... the caller writes bytes to "run.pcap"
//
//     Result<PcapCapture> capture = read_pcap(bytes_of_a_file);
//     if (!capture) { show(capture.error().message); return; }
//
// A file is a 24-byte header followed by one record per frame:
//
//     file header (24 bytes)              record header (16 bytes)
//     offset  size  field                 offset  size  field
//          0     4  magic number               0     4  seconds
//          4     2  major version (2)          4     4  fraction of a second:
//          6     2  minor version (4)                   ns or us (magic)
//          8     8  two zero words             8     4  captured length
//         16     4  snapshot length           12     4  original length
//         20     4  link type (1: Ethernet)   16     -  the frame
//
// The magic number says two things at once. Its value says the unit of the
// fraction: 0xA1B2C3D4 microseconds, 0xA1B23C4D nanoseconds. Its byte order
// says the byte order of every number in the file: the writer stored it in its
// own order, so a reader that sees D4 C3 B2 A1 knows the file is little-endian.
//
// The headers are little-endian, while the frames inside keep network byte
// order (big-endian): the file format and the packets are separate layers. We
// always write little-endian nanosecond files, on every platform, so the same
// run gives the same bytes everywhere. Reading accepts both units and both
// byte orders, because real captures use all four.

#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace netsim {

inline constexpr std::uint32_t PcapMagicMicroseconds = 0xA1B2C3D4;
inline constexpr std::uint32_t PcapMagicNanoseconds = 0xA1B23C4D;
inline constexpr std::uint16_t PcapVersionMajor = 2;
inline constexpr std::uint16_t PcapVersionMinor = 4;
inline constexpr std::size_t PcapFileHeaderSize = 24;
inline constexpr std::size_t PcapRecordHeaderSize = 16;

// The snapshot length we write: the most bytes of a frame a record may hold.
// Our frames are at most 1514 bytes, so nothing is ever cut.
inline constexpr std::uint32_t PcapSnapshotLength = 65535;

// Link types (tcpdump.org/linktypes.html). 1 is Ethernet II, our only one.
inline constexpr std::uint32_t PcapLinkTypeEthernet = 1;

// The longest record read_pcap() accepts: Wireshark's own limit for most link
// types. A length read from a file is never trusted, or a broken file could
// ask for gigabytes of memory.
inline constexpr std::uint32_t PcapMaxRecordLength = 262144;

// The last time a pcap file can hold: its seconds field is 32 bits, so the
// year 2106. A run starts at 1970-01-01 00:00:00 (time 0).
inline constexpr SimTime PcapMaxTime = (SimTime{0xFFFFFFFF} * Second) + (Second - 1);

// One captured frame.
struct PcapRecord {
    // Nanoseconds since 1970-01-01 00:00:00 UTC. For us, simulated time.
    SimTime time = 0;
    // How long the frame was on the wire. More than data.size() when the
    // capture cut it (a snapshot length shorter than the frame).
    std::uint32_t original_length = 0;
    std::vector<std::uint8_t> data; // the frame, from the destination address

    friend bool operator==(const PcapRecord&, const PcapRecord&) = default;
};

// What read_pcap() found in a file.
struct PcapCapture {
    std::uint32_t link_type = PcapLinkTypeEthernet;
    std::uint32_t snapshot_length = PcapSnapshotLength;
    bool nanoseconds = true;   // false: the file had microseconds
    bool little_endian = true; // the byte order of the file's headers
    std::vector<PcapRecord> records;
};

// The frames that crossed one link, in both directions, as a capture taken on
// that cable would show them: delivered frames only (a dropped frame never
// reached the cable), in order of the time their first bit left the sender.
[[nodiscard]] std::vector<PcapRecord> capture_link(std::span<const Transmission> record,
                                                   LinkId link);

// The frames that crossed every link, in order of start time, as a capture
// taken on all interfaces at once. A frame that crosses two links (through a
// switch) appears twice, once per link: capture_interface() shows each frame
// once, as tcpdump -i does.
[[nodiscard]] std::vector<PcapRecord> capture_all_links(std::span<const Transmission> record);

// The frames one interface saw, as `tcpdump -i eth0` run on that device shows
// them: every delivered frame it sent or received on its cable, in time order.
//
// Where a capture is taken sets its clock. A frame the interface sent is
// stamped with its start time, when its first bit left; a frame it received
// with its arrival time, when its last bit came in (that is when a network
// card hands a frame to the system, and when tcpdump sees it). So the same
// frame has different times in the captures of its two ends: the difference
// is the transmission time plus the propagation delay.
//
//     PC-A eth0 --- port1 SW-1 port3 --- eth0 PC-C
//
//     capture_interface(record, config, PC-A, 0)   A's ARP request at 0 (sent)
//     capture_interface(record, config, PC-C, 0)   the same request, flooded by
//                                                  the switch, at its arrival on C
//
// A frame still in flight is included with its arrival time, which may be
// later than the simulation's current time: a caller exporting a run that is
// still going should leave out the records after current_time(). Empty when
// the device or interface does not exist or has no cable. Frames that start
// or arrive at the same instant keep the order of the record.
[[nodiscard]] std::vector<PcapRecord> capture_interface(std::span<const Transmission> record,
                                                        const NetworkConfig& config,
                                                        DeviceId device,
                                                        std::uint32_t interface_index);

// A little-endian, nanosecond pcap file with link type Ethernet, holding the
// records in the order given. Every record must have a time no later than
// PcapMaxTime, at most PcapSnapshotLength bytes of data, and an original
// length at least as long as its data; breaking that is a bug in the caller
// and triggers NETSIM_CORE_ASSERT.
[[nodiscard]] std::vector<std::uint8_t> write_pcap(std::span<const PcapRecord> records);

// Reads a pcap file of any byte order, in microseconds or nanoseconds; times
// come back in nanoseconds. Fails, without reading further, when the file is
// shorter than its header, has an unknown magic number or a major version
// other than 2, or has a record that is cut short or longer than
// PcapMaxRecordLength. Any link type is accepted: check link_type.
[[nodiscard]] Result<PcapCapture> read_pcap(std::span<const std::uint8_t> bytes);

} // namespace netsim
