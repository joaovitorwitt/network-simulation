#include <netsim/ethernet.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::capture_all_links;
using netsim::capture_link;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::NetworkConfig;
using netsim::PcapCapture;
using netsim::PcapRecord;
using netsim::read_pcap;
using netsim::Result;
using netsim::SimTime;
using netsim::Simulation;
using netsim::write_pcap;

namespace {

// A frame of `size` bytes whose bytes count up from `first`.
std::vector<std::uint8_t> frame_of(std::size_t size, std::uint8_t first) {
    std::vector<std::uint8_t> frame(size);
    for (std::size_t i = 0; i < size; ++i) {
        frame[i] = static_cast<std::uint8_t>(first + i);
    }
    return frame;
}

PcapRecord record_at(SimTime time, std::vector<std::uint8_t> data) {
    PcapRecord record;
    record.time = time;
    record.original_length = static_cast<std::uint32_t>(data.size());
    record.data = std::move(data);
    return record;
}

std::vector<std::uint8_t> bytes_of(std::span<const std::uint8_t> bytes) {
    return {bytes.begin(), bytes.end()};
}

// A file written by write_pcap() with one 60-byte record.
std::vector<std::uint8_t> one_record_file() {
    const std::array<PcapRecord, 1> records{record_at(1'500'000'001, frame_of(60, 0))};
    return write_pcap(records);
}

// The error message of a read that is expected to fail, or "" if it worked.
std::string read_error(std::span<const std::uint8_t> bytes) {
    const Result<PcapCapture> capture = read_pcap(bytes);
    return capture ? std::string{} : capture.error().message;
}

// --- A big-endian, microsecond file, written by hand ---------------------------

// clang-format off
constexpr std::array<std::uint8_t, 24 + 16 + 4> BigEndianMicroseconds{
    0xA1, 0xB2, 0xC3, 0xD4, // magic: microseconds, written big-endian
    0x00, 0x02, 0x00, 0x04, // version 2.4
    0x00, 0x00, 0x00, 0x00, // reserved
    0x00, 0x00, 0x00, 0x00, // reserved
    0x00, 0x00, 0x05, 0xDC, // snapshot length 1500
    0x00, 0x00, 0x00, 0x01, // link type 1, Ethernet
    0x00, 0x00, 0x00, 0x02, // seconds 2
    0x00, 0x00, 0x00, 0x07, // microseconds 7
    0x00, 0x00, 0x00, 0x04, // captured length 4
    0x00, 0x00, 0x00, 0x3C, // original length 60: the capture cut it
    0xDE, 0xAD, 0xBE, 0xEF, // the data
};
// clang-format on

} // namespace

TEST_CASE("an empty capture is just the 24-byte header", "[pcap]") {
    const std::vector<std::uint8_t> bytes = write_pcap({});

    // clang-format off
    constexpr std::array<std::uint8_t, 24> Expected{
        0x4D, 0x3C, 0xB2, 0xA1, // magic 0xA1B23C4D, little-endian: nanoseconds
        0x02, 0x00, 0x04, 0x00, // version 2.4
        0x00, 0x00, 0x00, 0x00, // reserved
        0x00, 0x00, 0x00, 0x00, // reserved
        0xFF, 0xFF, 0x00, 0x00, // snapshot length 65535
        0x01, 0x00, 0x00, 0x00, // link type 1, Ethernet
    };
    // clang-format on
    CHECK(bytes == bytes_of(Expected));
}

TEST_CASE("a record holds seconds, nanoseconds and both lengths", "[pcap]") {
    const std::vector<std::uint8_t> bytes = one_record_file();
    REQUIRE(bytes.size() == 24 + 16 + 60);

    // clang-format off
    constexpr std::array<std::uint8_t, 16> ExpectedHeader{
        0x01, 0x00, 0x00, 0x00, // seconds 1
        0x01, 0x65, 0xCD, 0x1D, // nanoseconds 500000001 = 0x1DCD6501
        0x3C, 0x00, 0x00, 0x00, // captured length 60
        0x3C, 0x00, 0x00, 0x00, // original length 60
    };
    // clang-format on
    const std::span<const std::uint8_t> header = std::span{bytes}.subspan(24, 16);
    CHECK(bytes_of(header) == bytes_of(ExpectedHeader));
    CHECK(bytes_of(std::span{bytes}.subspan(40)) == frame_of(60, 0));
}

TEST_CASE("writing then reading gives back the same frames and times", "[pcap]") {
    std::vector<PcapRecord> records;
    records.push_back(record_at(0, frame_of(60, 0)));
    records.push_back(record_at(999'999'999, frame_of(98, 7)));
    records.push_back(record_at(3 * netsim::Second, frame_of(1514, 200)));
    records.push_back(record_at(netsim::PcapMaxTime, frame_of(14, 1)));
    PcapRecord cut = record_at(4 * netsim::Second, frame_of(20, 3));
    cut.original_length = 1514;
    records.push_back(cut);

    const std::vector<std::uint8_t> bytes = write_pcap(records);
    const Result<PcapCapture> read = read_pcap(bytes);
    REQUIRE(read);
    const PcapCapture& capture = read.value();
    CHECK(capture.link_type == netsim::PcapLinkTypeEthernet);
    CHECK(capture.snapshot_length == netsim::PcapSnapshotLength);
    CHECK(capture.nanoseconds);
    CHECK(capture.little_endian);
    CHECK(capture.records == records);
}

TEST_CASE("a big-endian microsecond file is read", "[pcap]") {
    const Result<PcapCapture> read = read_pcap(BigEndianMicroseconds);
    REQUIRE(read);
    const PcapCapture& capture = read.value();
    CHECK(!capture.nanoseconds);
    CHECK(!capture.little_endian);
    CHECK(capture.snapshot_length == 1500);
    CHECK(capture.link_type == 1);
    REQUIRE(capture.records.size() == 1);
    const PcapRecord& record = capture.records[0];
    CHECK(record.time == (2 * netsim::Second) + (7 * netsim::Microsecond));
    CHECK(record.original_length == 60);
    CHECK(record.data == std::vector<std::uint8_t>{0xDE, 0xAD, 0xBE, 0xEF});
}

TEST_CASE("a little-endian microsecond file is read", "[pcap]") {
    std::vector<std::uint8_t> bytes = one_record_file();
    bytes[0] = 0xD4; // magic 0xA1B2C3D4, little-endian
    bytes[1] = 0xC3;
    const Result<PcapCapture> read = read_pcap(bytes);
    REQUIRE(read);
    CHECK(!read.value().nanoseconds);
    REQUIRE(read.value().records.size() == 1);
    // The same fraction field, 500000001, now counts microseconds.
    CHECK(read.value().records[0].time == netsim::Second + (500'000'001 * netsim::Microsecond));
}

TEST_CASE("broken files are refused without crashing", "[pcap]") {
    const std::vector<std::uint8_t> good = one_record_file();
    REQUIRE(read_error(good).empty());

    SECTION("23 bytes") {
        CHECK(read_error(std::span{good}.first(23)) ==
              "invalid pcap file: 23 bytes is shorter than the 24-byte header");
    }
    SECTION("an unknown magic number") {
        std::vector<std::uint8_t> bytes = good;
        bytes[0] = 0x00;
        CHECK(read_error(bytes) == "invalid pcap file: unknown magic number");
    }
    SECTION("a major version other than 2") {
        std::vector<std::uint8_t> bytes = good;
        bytes[4] = 3;
        CHECK(read_error(bytes) == "invalid pcap file: version 3.4 is not 2.x");
    }
    SECTION("a record header cut in half") {
        CHECK(read_error(std::span{good}.first(24 + 8)) ==
              "invalid pcap file: record 1 has its header cut short");
    }
    SECTION("a record's data cut in half") {
        CHECK(read_error(std::span{good}.first(24 + 16 + 30)) ==
              "invalid pcap file: record 1 has its data cut short");
    }
    SECTION("a record claiming 4 GB") {
        std::vector<std::uint8_t> bytes = good;
        bytes[32] = 0xFF; // captured length 0xFFFFFFFF
        bytes[33] = 0xFF;
        bytes[34] = 0xFF;
        bytes[35] = 0xFF;
        CHECK(read_error(bytes) == "invalid pcap file: record 1 claims 4294967295 bytes, "
                                   "more than the limit of 262144");
    }
    SECTION("a record just over the limit") {
        std::vector<std::uint8_t> bytes = good;
        bytes[32] = 0x01; // 262145 = 0x00040001
        bytes[33] = 0x00;
        bytes[34] = 0x04;
        bytes[35] = 0x00;
        CHECK(read_error(bytes) == "invalid pcap file: record 1 claims 262145 bytes, "
                                   "more than the limit of 262144");
    }
}

// --- Capturing a run -------------------------------------------------------------

namespace {

// RFC 9542 documentation addresses.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr MacAddress MacB1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x03}};
constexpr MacAddress MacC{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x04}};
constexpr MacAddress MacA1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x05}};

DeviceConfig device(std::uint32_t id, std::string name, std::span<const MacAddress> macs) {
    DeviceConfig config;
    config.id = DeviceId{id};
    config.name = std::move(name);
    for (const MacAddress& mac : macs) {
        const std::string interface_name = "eth" + std::to_string(config.interfaces.size());
        config.interfaces.push_back({interface_name, mac, std::nullopt});
    }
    return config;
}

LinkConfig link(std::uint32_t id, std::uint32_t from, std::uint32_t to, std::uint32_t to_iface) {
    LinkConfig config;
    config.id = LinkId{id};
    config.a = {DeviceId{from}, 0};
    config.b = {DeviceId{to}, to_iface};
    return config;
}

// Schedules a test frame whose payload is the one byte `tag`.
bool send(Simulation& sim, SimTime time, std::uint32_t device, std::uint32_t interface_index,
          MacAddress destination, std::uint8_t tag) {
    netsim::SendTestFrame frame;
    frame.device = DeviceId{device};
    frame.interface_index = interface_index;
    frame.destination = destination;
    frame.payload.push_back(tag);
    return netsim::schedule_command(sim, time, frame).has_value();
}

// A (eth0 to B, eth1 without a cable), B (eth0 to A, eth1 to C) and C. Then
// at time 0: C sends to B on link 2; A sends to B on link 1; A sends on its
// unconnected eth1, which is dropped. At 1 ms, B answers A on link 1.
std::vector<netsim::Transmission> example_run() {
    const std::array<MacAddress, 2> macs_a{MacA, MacA1};
    const std::array<MacAddress, 2> macs_b{MacB0, MacB1};
    const std::array<MacAddress, 1> macs_c{MacC};
    NetworkConfig config;
    config.devices.push_back(device(1, "a", macs_a));
    config.devices.push_back(device(2, "b", macs_b));
    config.devices.push_back(device(3, "c", macs_c));
    config.links.push_back(link(1, 1, 2, 0));
    config.links.push_back(link(2, 3, 2, 1));

    Result<Simulation> created = netsim::create_simulation(config);
    if (!created) {
        return {};
    }
    Simulation& sim = created.value();
    const bool scheduled = send(sim, 0, 3, 0, MacB1, 3) && send(sim, 0, 1, 0, MacB0, 1) &&
                           send(sim, 0, 1, 1, MacB0, 9) &&
                           send(sim, netsim::Millisecond, 2, 0, MacA, 2);
    if (!scheduled) {
        return {};
    }
    netsim::advance_until(sim, netsim::Second, 1000);
    const std::span<const netsim::Transmission> record = netsim::transmissions(sim);
    return {record.begin(), record.end()};
}

// The tag of each test frame above: the first payload byte, right after the
// 14-byte Ethernet header (the rest is padding).
std::vector<std::uint8_t> payload_tags(const std::vector<PcapRecord>& records) {
    std::vector<std::uint8_t> tags;
    tags.reserve(records.size());
    for (const PcapRecord& record : records) {
        tags.push_back(record.data.size() > 14 ? record.data[14] : std::uint8_t{0});
    }
    return tags;
}

} // namespace

TEST_CASE("a capture holds the delivered frames in order of start time", "[pcap]") {
    const std::vector<netsim::Transmission> run = example_run();
    REQUIRE(run.size() == 4); // three delivered, one dropped

    SECTION("every link") {
        const std::vector<PcapRecord> records = capture_all_links(run);
        CHECK(payload_tags(records) == std::vector<std::uint8_t>{3, 1, 2});
        REQUIRE(records.size() == 3);
        CHECK(records[0].time == 0);
        CHECK(records[1].time == 0);
        CHECK(records[2].time == netsim::Millisecond);
        for (const PcapRecord& record : records) {
            CHECK(record.data.size() == netsim::EthernetMinFrameSize);
            CHECK(record.original_length == record.data.size());
        }
    }
    SECTION("one link, both directions") {
        CHECK(payload_tags(capture_link(run, LinkId{1})) == std::vector<std::uint8_t>{1, 2});
        CHECK(payload_tags(capture_link(run, LinkId{2})) == std::vector<std::uint8_t>{3});
        CHECK(capture_link(run, LinkId{7}).empty());
    }
    SECTION("the frames are the transmitted bytes") {
        const std::vector<PcapRecord> records = capture_link(run, LinkId{2});
        REQUIRE(records.size() == 1);
        CHECK(records[0].data == run[0].frame);
    }
}

TEST_CASE("a captured run written to pcap reads back the same", "[pcap]") {
    const std::vector<PcapRecord> records = capture_all_links(example_run());
    REQUIRE(records.size() == 3);
    const Result<PcapCapture> read = read_pcap(write_pcap(records));
    REQUIRE(read);
    CHECK(read.value().records == records);
}
