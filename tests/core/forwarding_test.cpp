#include <netsim/arp.hpp>
#include <netsim/checksum.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/packet_trace.hpp>
#include <netsim/ping.hpp>
#include <netsim/ping_text.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using netsim::ArpPacket;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::EtherTypeArp;
using netsim::EtherTypeIpv4;
using netsim::InterfaceConfig;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::make_ipv4_address;
using netsim::NetworkConfig;
using netsim::Result;
using netsim::RouteConfig;
using netsim::RouteKind;
using netsim::RouterAction;
using netsim::RouterCounters;
using netsim::RouterDecision;
using netsim::Second;
using netsim::Simulation;
using netsim::Transmission;

namespace {

constexpr std::uint64_t Unlimited = 10'000'000;

// RFC 9542 and RFC 5737 reserve these MAC and IPv4 addresses for documentation.
constexpr MacAddress MacA{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress MacB{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
constexpr MacAddress MacR1Eth0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF0}};
constexpr MacAddress MacR1Eth1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF1}};
constexpr MacAddress MacR2Eth0{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF2}};
constexpr MacAddress MacR2Eth1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0xF3}};
constexpr Ipv4Address IpA = make_ipv4_address(192, 0, 2, 1);
constexpr Ipv4Address IpR1Eth0 = make_ipv4_address(192, 0, 2, 254);
constexpr Ipv4Address IpB = make_ipv4_address(198, 51, 100, 1);
constexpr Ipv4Address IpR1Eth1 = make_ipv4_address(198, 51, 100, 254);
// Between two routers: R1 eth1 203.0.113.1/24, R2 eth0 203.0.113.2/24.
constexpr Ipv4Address IpR1Middle = make_ipv4_address(203, 0, 113, 1);
constexpr Ipv4Address IpR2Middle = make_ipv4_address(203, 0, 113, 2);

constexpr Ipv4Prefix prefix(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d,
                            std::uint8_t length) {
    return Ipv4Prefix{make_ipv4_address(a, b, c, d), length};
}

constexpr Ipv4Prefix SubnetA = prefix(192, 0, 2, 0, 24);
constexpr Ipv4Prefix SubnetB = prefix(198, 51, 100, 0, 24);
constexpr Ipv4Prefix Everything = prefix(0, 0, 0, 0, 0);

InterfaceConfig interface(std::string name, MacAddress mac, Ipv4Prefix ipv4) {
    InterfaceConfig result;
    result.name = std::move(name);
    result.mac = mac;
    result.ipv4 = ipv4;
    return result;
}

DeviceConfig host(std::uint32_t id, MacAddress mac, Ipv4Address ip, Ipv4Address gateway) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Host;
    device.name = "pc-" + std::to_string(id);
    device.interfaces.push_back(interface("eth0", mac, Ipv4Prefix{ip, 24}));
    device.default_gateway = gateway;
    return device;
}

DeviceConfig router(std::uint32_t id, InterfaceConfig eth0, InterfaceConfig eth1) {
    DeviceConfig device;
    device.id = DeviceId{id};
    device.kind = DeviceKind::Router;
    device.name = "r" + std::to_string(id);
    device.interfaces.push_back(std::move(eth0));
    device.interfaces.push_back(std::move(eth1));
    return device;
}

LinkConfig cable(std::uint32_t id, std::uint32_t device_a, std::uint32_t interface_a,
                 std::uint32_t device_b, std::uint32_t interface_b) {
    LinkConfig link;
    link.id = LinkId{id};
    link.a = {DeviceId{device_a}, interface_a};
    link.b = {DeviceId{device_b}, interface_b};
    return link;
}

// PC-A 192.0.2.1/24 (1) - link 1 - R1 (2) - link 2 - PC-B 198.51.100.1/24 (3).
NetworkConfig one_router() {
    NetworkConfig config;
    config.devices.push_back(host(1, MacA, IpA, IpR1Eth0));
    config.devices.push_back(router(2, interface("eth0", MacR1Eth0, Ipv4Prefix{IpR1Eth0, 24}),
                                    interface("eth1", MacR1Eth1, Ipv4Prefix{IpR1Eth1, 24})));
    config.devices.push_back(host(3, MacB, IpB, IpR1Eth1));
    config.links.push_back(cable(1, 1, 0, 2, 0));
    config.links.push_back(cable(2, 2, 1, 3, 0));
    return config;
}

// PC-A (1) - link 1 - R1 (2) - link 2 - R2 (4) - link 3 - PC-B (3), with a
// static route on each router to the far subnet.
NetworkConfig two_routers() {
    NetworkConfig config;
    config.devices.push_back(host(1, MacA, IpA, IpR1Eth0));
    DeviceConfig r1 = router(2, interface("eth0", MacR1Eth0, Ipv4Prefix{IpR1Eth0, 24}),
                             interface("eth1", MacR1Eth1, Ipv4Prefix{IpR1Middle, 24}));
    r1.routes.push_back(RouteConfig{SubnetB, IpR2Middle});
    DeviceConfig r2 = router(4, interface("eth0", MacR2Eth0, Ipv4Prefix{IpR2Middle, 24}),
                             interface("eth1", MacR2Eth1, Ipv4Prefix{IpR1Eth1, 24}));
    r2.routes.push_back(RouteConfig{SubnetA, IpR1Middle});
    config.devices.push_back(std::move(r1));
    config.devices.push_back(host(3, MacB, IpB, IpR1Eth1));
    config.devices.push_back(std::move(r2));
    config.links.push_back(cable(1, 1, 0, 2, 0));
    config.links.push_back(cable(2, 2, 1, 4, 0));
    config.links.push_back(cable(3, 4, 1, 3, 0));
    return config;
}

Simulation start(const NetworkConfig& config) {
    Result<Simulation> created = netsim::create_simulation(config);
    REQUIRE(created);
    return std::move(created.value());
}

// Pings `destination` from A and runs until the ping is over.
Simulation ping_from_a(const NetworkConfig& config, Ipv4Address destination,
                       std::uint8_t ttl = netsim::Ipv4DefaultTtl) {
    Simulation sim = start(config);
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = destination;
    ping.count = 1;
    ping.ttl = ttl;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 20 * Second, Unlimited);
    return sim;
}

std::span<const RouterDecision> decisions_of(const Simulation& sim) {
    return netsim::router_decisions(sim);
}

RouterCounters counters_of(const Simulation& sim, std::uint32_t device) {
    return netsim::router_counters(sim, DeviceId{device}).value_or(RouterCounters{});
}

netsim::PingProbe only_probe(const Simulation& sim) {
    const std::span<const netsim::PingRun> runs =
        netsim::ping_runs(sim, DeviceId{1}).value_or(std::span<const netsim::PingRun>{});
    REQUIRE(runs.size() == 1);
    REQUIRE(runs[0].probes.size() == 1);
    return runs[0].probes[0];
}

// What a frame carries, read for the checks below.
struct FrameView {
    netsim::EthernetHeader ethernet;
    std::vector<std::uint8_t> ip; // the IPv4 packet, without padding; empty for ARP
    netsim::ReceivedIpv4Header header;
    bool echo = false; // an ICMP echo request or reply
    bool echo_reply = false;
};

FrameView view(const Transmission& t) {
    FrameView result;
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    REQUIRE(frame);
    result.ethernet = frame.value().header;
    if (result.ethernet.ether_type != EtherTypeIpv4) {
        return result;
    }
    const Result<netsim::Ipv4Packet> packet = netsim::parse_ipv4_packet(frame.value().payload);
    REQUIRE(packet);
    result.header = packet.value().received;
    const std::span<const std::uint8_t> bytes =
        frame.value().payload.first(packet.value().received.total_length);
    result.ip.assign(bytes.begin(), bytes.end());
    if (result.header.header.protocol == netsim::Ipv4ProtocolIcmp) {
        const Result<netsim::IcmpMessage> message =
            netsim::parse_icmp_message(packet.value().payload);
        if (message) {
            const Result<netsim::IcmpEcho> echo = netsim::parse_icmp_echo(message.value());
            result.echo = echo.has_value();
            result.echo_reply = echo.has_value() && echo.value().is_reply;
        }
    }
    return result;
}

bool is_arp(const Transmission& t) {
    return view(t).ethernet.ether_type == EtherTypeArp;
}

ArpPacket arp_in(const Transmission& t) {
    const Result<netsim::EthernetFrame> frame = netsim::parse_ethernet_frame(t.frame);
    REQUIRE(frame);
    const Result<ArpPacket> arp = netsim::parse_arp_packet(frame.value().payload);
    REQUIRE(arp);
    return arp.value();
}

// The frames that crossed one link, in order.
std::vector<Transmission> on_link(const Simulation& sim, std::uint32_t link) {
    std::vector<Transmission> result;
    for (const Transmission& t : netsim::transmissions(sim)) {
        if (t.link == LinkId{link}) {
            result.push_back(t);
        }
    }
    return result;
}

// The echo requests (or replies) that crossed one link, in order.
std::vector<FrameView> echoes_on_link(const Simulation& sim, std::uint32_t link, bool replies) {
    std::vector<FrameView> result;
    for (const Transmission& t : on_link(sim, link)) {
        FrameView frame = view(t);
        if (frame.echo && frame.echo_reply == replies) {
            result.push_back(std::move(frame));
        }
    }
    return result;
}

// The header checksum computed from scratch over a 20-byte header.
std::uint16_t full_checksum(std::span<const std::uint8_t> packet) {
    std::array<std::uint8_t, netsim::Ipv4HeaderSize> header{};
    for (std::size_t i = 0; i < header.size(); ++i) {
        header[i] = packet[i];
    }
    header[10] = 0;
    header[11] = 0;
    return netsim::internet_checksum(header);
}

std::uint16_t checksum_field(std::span<const std::uint8_t> packet) {
    return static_cast<std::uint16_t>((unsigned{packet[10]} << 8U) | packet[11]);
}

// A frame carrying `packet`, from A to `destination`.
std::vector<std::uint8_t> ipv4_frame(const MacAddress& destination,
                                     std::span<const std::uint8_t> packet) {
    netsim::EthernetHeader header;
    header.destination = destination;
    header.source = MacA;
    header.ether_type = EtherTypeIpv4;
    Result<std::vector<std::uint8_t>> frame = netsim::build_ethernet_frame(header, packet);
    REQUIRE(frame);
    return std::move(frame.value());
}

std::vector<std::uint8_t> packet_to(Ipv4Address destination, std::uint8_t ttl = 64) {
    netsim::Ipv4Header header;
    header.ttl = ttl;
    header.protocol = netsim::Ipv4ProtocolUdp;
    header.source = IpA;
    header.destination = destination;
    const std::array<std::uint8_t, 4> payload{1, 2, 3, 4};
    Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(header, payload);
    REQUIRE(packet);
    return std::move(packet.value());
}

// Hands a frame straight to R1's eth0 in one_router(), at time 0.
std::optional<RouterDecision> receive_at_r1(Simulation& sim, std::span<const std::uint8_t> frame,
                                            netsim::detail::HostActions& actions) {
    auto& r1 = std::get<netsim::detail::RouterState>(sim.devices[1].state);
    return netsim::detail::router_receive_frame(r1, sim.config.devices[1], 0, 0, frame, 0, actions);
}

// An ICMP error that crossed a link, read for the checks below.
struct ErrorView {
    FrameView frame;
    std::uint8_t type = 0;
    std::uint8_t code = 0;
    std::vector<std::uint8_t> quoted;
    netsim::SimTime start_time = 0;
};

// The destination unreachable and time exceeded messages that crossed one
// link, in order.
std::vector<ErrorView> errors_on_link(const Simulation& sim, std::uint32_t link) {
    std::vector<ErrorView> result;
    for (const Transmission& t : on_link(sim, link)) {
        if (is_arp(t)) {
            continue;
        }
        ErrorView error;
        error.frame = view(t);
        if (error.frame.header.header.protocol != netsim::Ipv4ProtocolIcmp) {
            continue;
        }
        const Result<netsim::IcmpMessage> message = netsim::parse_icmp_message(
            std::span<const std::uint8_t>{error.frame.ip}.subspan(netsim::Ipv4HeaderSize));
        REQUIRE(message);
        const Result<netsim::IcmpError> parsed = netsim::parse_icmp_error(message.value());
        if (!parsed) {
            continue;
        }
        error.type = parsed.value().type;
        error.code = parsed.value().code;
        error.quoted.assign(parsed.value().quoted.begin(), parsed.value().quoted.end());
        error.start_time = t.start_time;
        result.push_back(std::move(error));
    }
    return result;
}

// The echo an error quotes; fails the test when it quotes none.
netsim::QuotedEcho quoted_echo(const ErrorView& error) {
    const Result<netsim::QuotedPacket> quoted = netsim::read_quoted_packet(error.quoted);
    REQUIRE(quoted);
    REQUIRE(quoted.value().echo.has_value());
    return quoted.value().echo.value_or(netsim::QuotedEcho{});
}

std::uint64_t errors_sent(const Simulation& sim, std::uint32_t device) {
    return netsim::host_counters(sim, DeviceId{device})
        .value_or(netsim::HostCounters{})
        .icmp_errors_sent;
}

// A packet with the fields the rules for ICMP errors look at.
struct PacketSpec {
    Ipv4Address source = IpA;
    Ipv4Address destination;
    std::uint8_t protocol = netsim::Ipv4ProtocolUdp;
    std::vector<std::uint8_t> payload{1, 2, 3, 4};
    std::uint16_t fragment_offset = 0;
    bool more_fragments = false;
};

std::vector<std::uint8_t> build(const PacketSpec& spec) {
    netsim::Ipv4Header header;
    header.source = spec.source;
    header.destination = spec.destination;
    header.protocol = spec.protocol;
    header.fragment_offset = spec.fragment_offset;
    header.more_fragments = spec.more_fragments;
    Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(header, spec.payload);
    REQUIRE(packet);
    return std::move(packet.value());
}

// 203.0.113.9 has no route in one_router(): R1 would answer network unreachable.
constexpr Ipv4Address Unrouted = make_ipv4_address(203, 0, 113, 9);

// How many ICMP errors R1 sends for this packet, arriving in a frame to its eth0.
std::uint64_t r1_errors_for(const PacketSpec& spec) {
    Simulation sim = start(one_router());
    netsim::detail::HostActions actions;
    (void)receive_at_r1(sim, ipv4_frame(MacR1Eth0, build(spec)), actions);
    return errors_sent(sim, 2);
}

// How many ICMP errors B sends for this packet, arriving in a frame to
// `frame_destination`.
std::uint64_t b_errors_for(const PacketSpec& spec, const MacAddress& frame_destination = MacB) {
    Simulation sim = start(one_router());
    auto& b = std::get<netsim::detail::HostState>(sim.devices[2].state);
    netsim::detail::HostActions actions;
    netsim::detail::host_receive_frame(b, sim.config.devices[2], 0, 0,
                                       ipv4_frame(frame_destination, build(spec)), actions);
    return errors_sent(sim, 3);
}

// An echo request with these identifier and sequence, as ICMP bytes.
std::vector<std::uint8_t> echo_request(std::uint16_t sequence) {
    netsim::IcmpEcho echo;
    echo.identifier = 0x0042;
    echo.sequence = sequence;
    return netsim::build_icmp_echo(echo);
}

} // namespace

// --- The incremental checksum ------------------------------------------------------

TEST_CASE("update_internet_checksum follows the example of RFC 1624", "[forwarding]") {
    // RFC 1624, section 4: the other words sum to 0xCD7A, and m = 0x5555
    // changes to 0x3285.
    const std::array<std::uint8_t, 4> before{0xCD, 0x7A, 0x55, 0x55};
    const std::array<std::uint8_t, 4> after{0xCD, 0x7A, 0x32, 0x85};
    CHECK(netsim::internet_checksum(before) == 0xDD2F);
    CHECK(netsim::internet_checksum(after) == 0x0000);
    // Equation 3 gives 0x0000; the older equation of RFC 1141 gave 0xFFFF.
    CHECK(netsim::update_internet_checksum(0xDD2F, 0x5555, 0x3285) == 0x0000);
    // And back again.
    CHECK(netsim::update_internet_checksum(0x0000, 0x3285, 0x5555) == 0xDD2F);
}

TEST_CASE("Decrementing the TTL incrementally gives the recomputed checksum", "[forwarding]") {
    struct Header {
        std::uint16_t identification;
        Ipv4Address source;
        Ipv4Address destination;
        std::uint8_t protocol;
    };
    std::vector<Header> headers{
        {1, IpA, IpB, netsim::Ipv4ProtocolIcmp},
        {
            0xFFFF,
            make_ipv4_address(255, 255, 255, 254),
            make_ipv4_address(255, 255, 255, 255),
            0xFF,
        },
        {0, make_ipv4_address(0, 0, 0, 1), make_ipv4_address(0, 0, 0, 0), 0},
    };
    // A header whose checksum is exactly 0x0000 at TTL 128, so the loop below
    // crosses the point where the checksum wraps: with identification 0 its
    // checksum C is the complement of the sum S of the other words; setting
    // the identification to C makes the sum S + ~S = 0xFFFF, whose complement
    // is 0x0000.
    netsim::Ipv4Header zero;
    zero.ttl = 128;
    zero.protocol = netsim::Ipv4ProtocolUdp;
    zero.source = IpA;
    zero.destination = IpB;
    const Result<std::vector<std::uint8_t>> probe = netsim::build_ipv4_packet(zero, {});
    REQUIRE(probe);
    headers.push_back({checksum_field(probe.value()), IpA, IpB, netsim::Ipv4ProtocolUdp});

    for (std::size_t h = 0; h < headers.size(); ++h) {
        netsim::Ipv4Header header;
        header.identification = headers[h].identification;
        header.source = headers[h].source;
        header.destination = headers[h].destination;
        header.protocol = headers[h].protocol;
        for (unsigned ttl = 255; ttl >= 2; --ttl) {
            header.ttl = static_cast<std::uint8_t>(ttl);
            const Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(header, {});
            REQUIRE(packet);
            const std::vector<std::uint8_t>& bytes = packet.value();
            const auto old_word = static_cast<std::uint16_t>((ttl << 8U) | header.protocol);
            const auto new_word = static_cast<std::uint16_t>(((ttl - 1U) << 8U) | header.protocol);
            std::vector<std::uint8_t> decremented = bytes;
            decremented[8] = static_cast<std::uint8_t>(ttl - 1U);
            INFO("header " << h << ", TTL " << ttl);
            CHECK(netsim::update_internet_checksum(checksum_field(bytes), old_word, new_word) ==
                  full_checksum(decremented));
        }
    }
    // The 0x0000 header did reach 0x0000.
    zero.identification = headers.back().identification;
    const Result<std::vector<std::uint8_t>> wrapped = netsim::build_ipv4_packet(zero, {});
    REQUIRE(wrapped);
    CHECK(checksum_field(wrapped.value()) == 0x0000);
}

// --- One router ----------------------------------------------------------------------

TEST_CASE("A ping crosses a router: new MAC addresses, TTL 63, same IP packet", "[forwarding]") {
    const Simulation sim = ping_from_a(one_router(), IpB);

    const std::vector<FrameView> requests_1 = echoes_on_link(sim, 1, false);
    const std::vector<FrameView> requests_2 = echoes_on_link(sim, 2, false);
    REQUIRE(requests_1.size() == 1);
    REQUIRE(requests_2.size() == 1);
    const FrameView& in = requests_1[0];
    const FrameView& out = requests_2[0];

    CHECK(in.ethernet.source == MacA);
    CHECK(in.ethernet.destination == MacR1Eth0);
    CHECK(out.ethernet.source == MacR1Eth1);
    CHECK(out.ethernet.destination == MacB);
    CHECK(out.header.header.identification == in.header.header.identification);
    CHECK(out.header.header.source == IpA);
    CHECK(out.header.header.destination == IpB);
    CHECK(in.header.header.ttl == 64);
    CHECK(out.header.header.ttl == 63);
    CHECK(out.header.checksum == full_checksum(out.ip));

    // The reply comes back through the router with TTL 63 too.
    const std::vector<FrameView> replies_1 = echoes_on_link(sim, 1, true);
    REQUIRE(replies_1.size() == 1);
    CHECK(replies_1[0].ethernet.source == MacR1Eth0);
    CHECK(replies_1[0].ethernet.destination == MacA);
    CHECK(replies_1[0].header.header.ttl == 63);
    const netsim::PingProbe probe = only_probe(sim);
    CHECK(probe.outcome == netsim::PingOutcome::Reply);
    CHECK(probe.reply_ttl == 63);
}

TEST_CASE("A forwarded packet is the received one but for TTL and checksum", "[forwarding]") {
    // A 24-byte packet: its frame is padded to 46 bytes of payload on both
    // links, and the padding is not part of what the router forwards.
    Simulation sim = start(one_router());
    netsim::SendIpv4Packet send;
    send.device = DeviceId{1};
    send.destination = IpB;
    send.protocol = netsim::Ipv4ProtocolUdp;
    send.payload = {0xDE, 0xAD, 0xBE, 0xEF};
    REQUIRE(netsim::schedule_command(sim, 0, send));
    netsim::advance_until(sim, 5 * Second, Unlimited);

    std::vector<std::vector<std::uint8_t>> packets;
    for (const std::uint32_t link : {1U, 2U}) {
        for (const Transmission& t : on_link(sim, link)) {
            if (!is_arp(t)) {
                packets.push_back(view(t).ip);
            }
        }
    }
    REQUIRE(packets.size() == 2);
    const std::vector<std::uint8_t>& in = packets[0];
    const std::vector<std::uint8_t>& out = packets[1];
    REQUIRE(in.size() == 24);
    REQUIRE(out.size() == 24);
    for (std::size_t i = 0; i < in.size(); ++i) {
        INFO("byte " << i);
        if (i == 8) {
            CHECK(out[i] == in[i] - 1); // the TTL
        } else if (i != 10 && i != 11) {
            CHECK(out[i] == in[i]);
        }
    }
    CHECK(checksum_field(out) == full_checksum(out));
}

TEST_CASE("ARP happens on both sides of the router, and each step is recorded", "[forwarding]") {
    const Simulation sim = ping_from_a(one_router(), IpB);

    // Link 1: A asks for its gateway, R1 answers, then the echo request; the
    // reply comes back later.
    const std::vector<Transmission> link_1 = on_link(sim, 1);
    REQUIRE(link_1.size() == 4);
    CHECK(arp_in(link_1[0]).target_ip == IpR1Eth0);
    CHECK(arp_in(link_1[1]).operation == netsim::ArpOperationReply);
    // Link 2: R1 asks for B on its eth1, B answers; then the request and the
    // reply. B learned R1 from its request, so B does not ask.
    const std::vector<Transmission> link_2 = on_link(sim, 2);
    REQUIRE(link_2.size() == 4);
    CHECK(link_2[0].sender == DeviceId{2});
    CHECK(arp_in(link_2[0]).sender_ip == IpR1Eth1);
    CHECK(arp_in(link_2[0]).target_ip == IpB);
    CHECK(link_2[1].sender == DeviceId{3});
    CHECK(arp_in(link_2[1]).operation == netsim::ArpOperationReply);

    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 2);

    const RouterDecision& request = decisions[0];
    CHECK(request.device == DeviceId{2});
    CHECK(request.action == RouterAction::Forwarded);
    CHECK(request.in_interface == 0);
    CHECK(request.transmission == link_1[2].number);
    CHECK(request.time == link_1[2].arrival_time);
    CHECK(request.source == IpA);
    CHECK(request.destination == IpB);
    REQUIRE(request.route.has_value());
    CHECK(request.route.value_or(netsim::Route{}).destination == SubnetB);
    CHECK(request.route.value_or(netsim::Route{}).kind == RouteKind::Connected);
    CHECK(request.next_hop == IpB);
    CHECK(request.out_interface == 1U);
    CHECK(request.ttl_before == 64);
    CHECK(request.ttl_after == 63);
    // R1 asked for B the moment the request arrived, and sent the request on
    // when B answered; that frame points to the decision.
    CHECK(link_2[0].start_time == request.time);
    CHECK(link_2[2].decision == 0U);
    CHECK(link_2[2].start_time == link_2[1].arrival_time);

    const RouterDecision& reply = decisions[1];
    CHECK(reply.action == RouterAction::Forwarded);
    CHECK(reply.in_interface == 1);
    CHECK(reply.transmission == link_2[3].number);
    CHECK(reply.next_hop == IpA);
    CHECK(reply.out_interface == 0U);
    // R1 knew A from its request: the reply leaves at once.
    CHECK(link_1[3].decision == 1U);
    CHECK(link_1[3].start_time == reply.time);

    // Frames that R1 made itself point to no decision.
    CHECK_FALSE(link_1[1].decision.has_value());
    CHECK_FALSE(link_2[0].decision.has_value());

    RouterCounters expected;
    expected.forwarded = 2;
    CHECK(counters_of(sim, 2) == expected);
}

TEST_CASE("A packet with TTL 1 is not forwarded; with TTL 2 it arrives with 1", "[forwarding]") {
    const Simulation expired = ping_from_a(one_router(), IpB, 1);
    CHECK(on_link(expired, 2).empty());
    const std::span<const RouterDecision> decisions = decisions_of(expired);
    REQUIRE(decisions.size() == 1);
    CHECK(decisions[0].action == RouterAction::TtlExpired);
    CHECK(decisions[0].icmp_error_sent);
    CHECK(decisions[0].ttl_before == 1);
    CHECK(decisions[0].ttl_after == 1);
    CHECK(decisions[0].out_interface == 1U); // the route was looked up first
    CHECK(counters_of(expired, 2).ttl_expired == 1);
    CHECK(only_probe(expired).outcome == netsim::PingOutcome::TimeExceeded);

    const Simulation arrives = ping_from_a(one_router(), IpB, 2);
    const std::vector<FrameView> requests = echoes_on_link(arrives, 2, false);
    REQUIRE(requests.size() == 1);
    CHECK(requests[0].header.header.ttl == 1);
    CHECK(only_probe(arrives).outcome == netsim::PingOutcome::Reply);
}

TEST_CASE("A destination with no route is dropped as NoRoute", "[forwarding]") {
    const Simulation sim = ping_from_a(one_router(), make_ipv4_address(203, 0, 113, 9));
    CHECK(on_link(sim, 2).empty());
    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 1);
    CHECK(decisions[0].action == RouterAction::NoRoute);
    CHECK(decisions[0].icmp_error_sent);
    CHECK_FALSE(decisions[0].route.has_value());
    CHECK_FALSE(decisions[0].next_hop.has_value());
    CHECK_FALSE(decisions[0].out_interface.has_value());
    CHECK(counters_of(sim, 2).no_route == 1);
}

TEST_CASE("A next hop that never answers ARP is NextHopUnreachable 3 s later", "[forwarding]") {
    const Ipv4Address nobody = make_ipv4_address(198, 51, 100, 77);
    const Simulation sim = ping_from_a(one_router(), nobody);

    // Three requests for the missing address, one second apart, and nothing
    // else on link 2.
    const std::vector<Transmission> link_2 = on_link(sim, 2);
    REQUIRE(link_2.size() == 3);
    for (const Transmission& t : link_2) {
        CHECK(arp_in(t).target_ip == nobody);
    }

    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 2);
    CHECK(decisions[0].action == RouterAction::Forwarded);
    CHECK(decisions[1].action == RouterAction::NextHopUnreachable);
    CHECK_FALSE(decisions[0].icmp_error_sent);
    CHECK(decisions[1].icmp_error_sent);
    CHECK(decisions[1].time == decisions[0].time + (3 * Second));
    CHECK(decisions[1].transmission == decisions[0].transmission);
    CHECK(decisions[1].next_hop == nobody);
    CHECK(decisions[1].out_interface == 1U);

    RouterCounters expected;
    expected.forwarded = 1;
    expected.next_hop_unreachable = 1;
    CHECK(counters_of(sim, 2) == expected);
    // A packet the router forwards is not its own failure.
    CHECK(netsim::send_failures(sim).empty());
}

TEST_CASE("A directed broadcast to a router's subnet is not forwarded", "[forwarding]") {
    const Simulation sim = ping_from_a(one_router(), make_ipv4_address(198, 51, 100, 255));
    CHECK(on_link(sim, 2).empty());
    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 1);
    CHECK(decisions[0].action == RouterAction::Delivered);
    CHECK(counters_of(sim, 2).delivered == 1);
    // A broadcast echo request gets no reply (Linux's default).
    CHECK(only_probe(sim).outcome == netsim::PingOutcome::NoReply);
}

TEST_CASE("A ping to the router itself is recorded as Delivered", "[forwarding]") {
    const Simulation sim = ping_from_a(one_router(), IpR1Eth1);
    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 1);
    CHECK(decisions[0].action == RouterAction::Delivered);
    CHECK(only_probe(sim).outcome == netsim::PingOutcome::Reply);
    CHECK(only_probe(sim).reply_ttl == 64);
}

TEST_CASE("A packet in a broadcast frame is not forwarded", "[forwarding]") {
    Simulation sim = start(one_router());
    netsim::detail::HostActions actions;
    const std::optional<RouterDecision> decision =
        receive_at_r1(sim, ipv4_frame(netsim::BroadcastMac, packet_to(IpB)), actions);
    REQUIRE(decision.has_value());
    CHECK(decision.value_or(RouterDecision{}).action == RouterAction::DroppedBroadcast);
    CHECK(actions.frames.empty());
}

TEST_CASE("A packet with a wrong checksum is dropped as invalid", "[forwarding]") {
    Simulation sim = start(one_router());
    std::vector<std::uint8_t> packet = packet_to(IpB);
    packet[11] = static_cast<std::uint8_t>(packet[11] ^ 0x01U);
    netsim::detail::HostActions actions;
    const std::optional<RouterDecision> decision =
        receive_at_r1(sim, ipv4_frame(MacR1Eth0, packet), actions);
    REQUIRE(decision.has_value());
    const RouterDecision d = decision.value_or(RouterDecision{});
    CHECK(d.action == RouterAction::DroppedInvalid);
    CHECK(d.destination == IpB); // what could be read is kept
    CHECK(d.ttl_before == 64);
    CHECK(actions.frames.empty());
}

TEST_CASE("ARP frames add no router decision", "[forwarding]") {
    Simulation sim = start(one_router());
    netsim::EthernetHeader header;
    header.destination = netsim::BroadcastMac;
    header.source = MacA;
    header.ether_type = EtherTypeArp;
    const Result<std::vector<std::uint8_t>> frame = netsim::build_ethernet_frame(
        header, netsim::build_arp_packet(netsim::make_arp_request(MacA, IpA, IpR1Eth0)));
    REQUIRE(frame);
    netsim::detail::HostActions actions;
    CHECK_FALSE(receive_at_r1(sim, frame.value(), actions).has_value());
    CHECK(actions.frames.size() == 1); // the ARP reply
}

// --- Several routers -----------------------------------------------------------------

TEST_CASE("A ping crosses two routers and arrives with TTL 62", "[forwarding]") {
    const Simulation sim = ping_from_a(two_routers(), IpB);
    const std::vector<FrameView> requests = echoes_on_link(sim, 3, false);
    REQUIRE(requests.size() == 1);
    CHECK(requests[0].ethernet.source == MacR2Eth1);
    CHECK(requests[0].header.header.ttl == 62);

    const std::vector<FrameView> middle = echoes_on_link(sim, 2, false);
    REQUIRE(middle.size() == 1);
    CHECK(middle[0].ethernet.source == MacR1Eth1);
    CHECK(middle[0].ethernet.destination == MacR2Eth0);

    const netsim::PingProbe probe = only_probe(sim);
    CHECK(probe.outcome == netsim::PingOutcome::Reply);
    CHECK(probe.reply_ttl == 62);

    // R1 sent the request to its static route's next hop.
    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(!decisions.empty());
    CHECK(decisions[0].device == DeviceId{2});
    CHECK(decisions[0].route.value_or(netsim::Route{}).kind == RouteKind::Static);
    CHECK(decisions[0].next_hop == IpR2Middle);
}

TEST_CASE("A routing loop ends when the TTL runs out", "[forwarding]") {
    // Each router's default route points to the other. 198.18.0.1 (RFC 2544) is on
    // neither router's subnets.
    NetworkConfig config = two_routers();
    config.devices[1].routes = {RouteConfig{Everything, IpR2Middle}};
    config.devices[3].routes = {RouteConfig{Everything, IpR1Middle}};
    const Simulation sim = ping_from_a(config, make_ipv4_address(198, 18, 0, 1));

    // 64 on link 1, then 63 crossings of link 2, from TTL 63 down to 1.
    CHECK(echoes_on_link(sim, 1, false).size() == 1);
    const std::vector<FrameView> loop = echoes_on_link(sim, 2, false);
    REQUIRE(loop.size() == 63);
    for (std::size_t i = 0; i < loop.size(); ++i) {
        CHECK(std::size_t{loop[i].header.header.ttl} == 63 - i);
    }

    // 63 forwards, then R2 gets the packet with TTL 1 (link 2 is crossed an
    // odd number of times) and sends a time exceeded, which R1 forwards to A.
    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 65);
    for (std::size_t i = 0; i < 63; ++i) {
        CHECK(decisions[i].action == RouterAction::Forwarded);
    }
    CHECK(decisions[63].action == RouterAction::TtlExpired);
    CHECK(decisions[63].device == DeviceId{4});
    CHECK(decisions[63].ttl_before == 1);
    CHECK(decisions[64].action == RouterAction::Forwarded);
    CHECK(decisions[64].device == DeviceId{2});
    CHECK(decisions[64].source == IpR2Middle);
    CHECK(decisions[64].destination == IpA);
    CHECK(counters_of(sim, 2).forwarded + counters_of(sim, 4).forwarded == 64);

    // The loop ends with one time exceeded, from R2, back at A.
    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].type == netsim::IcmpTypeTimeExceeded);
    CHECK(errors[0].frame.header.header.source == IpR2Middle);
    CHECK(errors[0].frame.header.header.destination == IpA);
    CHECK(errors[0].frame.header.header.ttl == 63);
    CHECK(errors_on_link(sim, 2).size() == 1);
}

TEST_CASE("The same run gives the same router decisions twice", "[forwarding]") {
    const Simulation first = ping_from_a(two_routers(), IpB);
    const Simulation second = ping_from_a(two_routers(), IpB);
    CHECK(decisions_of(first).size() == 4);
    const std::span<const RouterDecision> a = decisions_of(first);
    const std::span<const RouterDecision> b = decisions_of(second);
    CHECK(std::vector<RouterDecision>(a.begin(), a.end()) ==
          std::vector<RouterDecision>(b.begin(), b.end()));
    const std::span<const Transmission> c = netsim::transmissions(first);
    const std::span<const Transmission> d = netsim::transmissions(second);
    CHECK(std::vector<Transmission>(c.begin(), c.end()) ==
          std::vector<Transmission>(d.begin(), d.end()));
}

// --- ICMP errors -------------------------------------------------------------------

TEST_CASE("A ping with TTL 1 gets a time exceeded from the router's address on A's side",
          "[forwarding][icmp]") {
    const Simulation sim = ping_from_a(one_router(), IpB, 1);
    const std::vector<FrameView> requests = echoes_on_link(sim, 1, false);
    REQUIRE(requests.size() == 1);
    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 1);
    const ErrorView& error = errors[0];

    CHECK(error.type == netsim::IcmpTypeTimeExceeded);
    CHECK(error.code == netsim::IcmpCodeTtlExceeded);
    // RFC 1812, 4.3.2.4 and 4.3.2.5, and Linux's defaults: from the address of
    // the interface it leaves by, TTL 64, TOS 0xc0, DF clear.
    const netsim::Ipv4Header& header = error.frame.header.header;
    CHECK(header.source == IpR1Eth0);
    CHECK(header.destination == IpA);
    CHECK(header.ttl == 64);
    CHECK(header.dscp_ecn == 0xC0);
    CHECK_FALSE(header.dont_fragment);
    CHECK(header.protocol == netsim::Ipv4ProtocolIcmp);
    CHECK(error.frame.ethernet.source == MacR1Eth0);
    CHECK(error.frame.ethernet.destination == MacA);

    // The whole 84-byte request, as it arrived: TTL 1.
    CHECK(error.quoted == requests[0].ip);
    CHECK(quoted_echo(error).sequence == 1);
    // At once: R1 learned A's address from A's ARP request.
    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 1);
    CHECK(error.start_time == decisions[0].time);
    CHECK(errors_sent(sim, 2) == 1);
}

TEST_CASE("No route gets a network unreachable", "[forwarding][icmp]") {
    const Simulation sim = ping_from_a(one_router(), Unrouted);
    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].type == netsim::IcmpTypeDestinationUnreachable);
    CHECK(errors[0].code == netsim::IcmpCodeNetworkUnreachable);
    CHECK(errors[0].frame.header.header.source == IpR1Eth0);
    CHECK(errors[0].frame.header.header.ttl == 64);
    CHECK(quoted_echo(errors[0]).sequence == 1);
}

TEST_CASE("A TTL of 1 with no route gets network unreachable, not time exceeded",
          "[forwarding][icmp]") {
    // The route comes first, as on Linux (router.hpp).
    const Simulation sim = ping_from_a(one_router(), Unrouted, 1);
    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].type == netsim::IcmpTypeDestinationUnreachable);
    CHECK(errors[0].code == netsim::IcmpCodeNetworkUnreachable);
}

TEST_CASE("Three packets waiting for a silent next hop get three host unreachables",
          "[forwarding][icmp]") {
    const Ipv4Address nobody = make_ipv4_address(198, 51, 100, 77);
    Simulation sim = start(one_router());
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = nobody;
    ping.count = 3; // one per second: all three wait for the same ARP
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 20 * Second, Unlimited);

    const std::span<const RouterDecision> decisions = decisions_of(sim);
    REQUIRE(decisions.size() == 6); // 3 Forwarded, then 3 NextHopUnreachable
    const netsim::SimTime gave_up = decisions[3].time;
    CHECK(decisions[3].action == RouterAction::NextHopUnreachable);
    CHECK(gave_up == decisions[0].time + (3 * Second));

    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 3);
    for (std::size_t i = 0; i < errors.size(); ++i) {
        INFO("error " << i);
        CHECK(errors[i].type == netsim::IcmpTypeDestinationUnreachable);
        CHECK(errors[i].code == netsim::IcmpCodeHostUnreachable);
        CHECK(errors[i].frame.header.header.source == IpR1Eth0);
        // Handed to the cable when ARP gave up; the other two wait their turn.
        CHECK(errors[i].start_time >= gave_up);
        CHECK(errors[i].start_time < gave_up + netsim::Millisecond);
        // Linux quotes the packet as it waited, with its TTL already decremented.
        const Result<netsim::QuotedPacket> quoted = netsim::read_quoted_packet(errors[i].quoted);
        REQUIRE(quoted);
        CHECK(quoted.value().header.header.ttl == 63);
        CHECK(quoted_echo(errors[i]).sequence == i + 1);
    }
    CHECK(errors_sent(sim, 2) == 3);
    CHECK(netsim::send_failures(sim).empty());
}

TEST_CASE("An unknown protocol gets a protocol unreachable from the host", "[forwarding][icmp]") {
    Simulation sim = start(one_router());
    netsim::SendIpv4Packet send;
    send.device = DeviceId{1};
    send.destination = IpB;
    send.protocol = 253; // RFC 3692: for experiments
    send.payload = {1, 2, 3, 4};
    REQUIRE(netsim::schedule_command(sim, 0, send));
    netsim::advance_until(sim, 5 * Second, Unlimited);

    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].type == netsim::IcmpTypeDestinationUnreachable);
    CHECK(errors[0].code == netsim::IcmpCodeProtocolUnreachable);
    // From the address the packet was sent to, one router away.
    CHECK(errors[0].frame.header.header.source == IpB);
    CHECK(errors[0].frame.header.header.ttl == 63);
    // The packet as B received it: 24 bytes, TTL 63.
    REQUIRE(errors[0].quoted.size() == 24);
    CHECK(errors[0].quoted[8] == 63);
    CHECK(errors[0].quoted[9] == 253);

    const netsim::HostCounters b =
        netsim::host_counters(sim, DeviceId{3}).value_or(netsim::HostCounters{});
    CHECK(b.ipv4_unknown_protocol == 1);
    CHECK(b.icmp_errors_sent == 1);
}

TEST_CASE("A router answers an unknown protocol for itself from that address",
          "[forwarding][icmp]") {
    Simulation sim = start(one_router());
    netsim::SendIpv4Packet send;
    send.device = DeviceId{1};
    send.destination = IpR1Eth1; // the far side's address, through eth0
    send.protocol = 253;
    REQUIRE(netsim::schedule_command(sim, 0, send));
    netsim::advance_until(sim, 5 * Second, Unlimited);

    const std::vector<ErrorView> errors = errors_on_link(sim, 1);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].code == netsim::IcmpCodeProtocolUnreachable);
    CHECK(errors[0].frame.header.header.source == IpR1Eth1);
    CHECK(errors[0].frame.header.header.ttl == 64);
}

TEST_CASE("UDP and TCP get no protocol unreachable: Linux has them", "[forwarding][icmp]") {
    CHECK(b_errors_for(PacketSpec{IpA, IpB, netsim::Ipv4ProtocolUdp}) == 0);
    CHECK(b_errors_for(PacketSpec{IpA, IpB, netsim::Ipv4ProtocolTcp}) == 0);
    CHECK(b_errors_for(PacketSpec{IpA, IpB, 253}) == 1);
}

// --- When no ICMP error is sent (RFC 1812, 4.3.2.7; RFC 1122, 3.2.2) ----------------

TEST_CASE("No ICMP error about an ICMP error, but one about an echo", "[forwarding][icmp]") {
    // A time exceeded on its way to an unrouted address.
    const std::vector<std::uint8_t> original = build(PacketSpec{IpA, IpB});
    netsim::IcmpError time_exceeded;
    time_exceeded.type = netsim::IcmpTypeTimeExceeded;
    time_exceeded.quoted = original;
    CHECK(r1_errors_for(PacketSpec{IpA, Unrouted, netsim::Ipv4ProtocolIcmp,
                                   netsim::build_icmp_error(time_exceeded)}) == 0);
    // Nor about an ICMP message too short to have a type.
    CHECK(r1_errors_for(PacketSpec{IpA, Unrouted, netsim::Ipv4ProtocolIcmp, {}}) == 0);
    // An echo request is not an error: it gets one.
    CHECK(r1_errors_for(PacketSpec{IpA, Unrouted, netsim::Ipv4ProtocolIcmp, echo_request(1)}) == 1);
}

TEST_CASE("No ICMP error about a packet sent to a broadcast address", "[forwarding][icmp]") {
    // B does not know protocol 253, but the packet was sent to many.
    CHECK(b_errors_for(PacketSpec{IpA, make_ipv4_address(255, 255, 255, 255), 253}) == 0);
    CHECK(b_errors_for(PacketSpec{IpA, make_ipv4_address(198, 51, 100, 255), 253}) == 0);
    CHECK(b_errors_for(PacketSpec{IpA, IpB, 253}) == 1);
}

TEST_CASE("No ICMP error about a packet sent to a multicast address", "[forwarding][icmp]") {
    // Neither hosts nor routers get this far with one: is_for_host() is false
    // for a group and routers drop it before the route lookup. The rule holds
    // on its own all the same.
    const NetworkConfig config = one_router();
    const DeviceConfig& r1 = config.devices[1];
    CHECK_FALSE(netsim::detail::may_send_icmp_error(
        r1, build(PacketSpec{IpA, make_ipv4_address(224, 0, 0, 9)}), false));
    CHECK(netsim::detail::may_send_icmp_error(r1, build(PacketSpec{IpA, Unrouted}), false));
}

TEST_CASE("No ICMP error about a packet in a link-layer broadcast frame", "[forwarding][icmp]") {
    // Addressed to B, but in a frame to every station.
    CHECK(b_errors_for(PacketSpec{IpA, IpB, 253}, netsim::BroadcastMac) == 0);
    CHECK(b_errors_for(PacketSpec{IpA, IpB, 253}, MacB) == 1);
}

TEST_CASE("No ICMP error about a packet whose source is not one host", "[forwarding][icmp]") {
    const std::array<Ipv4Address, 5> sources{
        make_ipv4_address(0, 0, 0, 0),         make_ipv4_address(127, 0, 0, 1),
        make_ipv4_address(255, 255, 255, 255), make_ipv4_address(224, 0, 0, 5),
        make_ipv4_address(192, 0, 2, 255), // the broadcast of R1's eth0 subnet
    };
    for (const Ipv4Address source : sources) {
        INFO("source " << netsim::to_string(source));
        CHECK(r1_errors_for(PacketSpec{source, Unrouted}) == 0);
    }
    CHECK(r1_errors_for(PacketSpec{IpA, Unrouted}) == 1);
}

TEST_CASE("No ICMP error about a fragment other than the first", "[forwarding][icmp]") {
    PacketSpec later;
    later.destination = Unrouted;
    later.fragment_offset = 1;
    CHECK(r1_errors_for(later) == 0);
    PacketSpec first;
    first.destination = Unrouted;
    first.more_fragments = true;
    CHECK(r1_errors_for(first) == 1);
}

// --- Ping reports ICMP errors ----------------------------------------------------------

namespace {

// Pings `destination` from A `count` times and runs until the ping is over.
Simulation ping_n_from_a(const NetworkConfig& config, Ipv4Address destination, std::uint32_t count,
                         std::uint8_t ttl = netsim::Ipv4DefaultTtl) {
    Simulation sim = start(config);
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = destination;
    ping.count = count;
    ping.ttl = ttl;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 30 * Second, Unlimited);
    return sim;
}

netsim::PingRun run_of_a(const Simulation& sim) {
    const std::span<const netsim::PingRun> runs =
        netsim::ping_runs(sim, DeviceId{1}).value_or(std::span<const netsim::PingRun>{});
    REQUIRE(runs.size() == 1);
    return runs[0];
}

// What A's ping prints for the lines about each probe (no header, no statistics).
std::string probe_lines_of_a(const Simulation& sim, const netsim::PingRun& run) {
    const std::string all = netsim::ping_lines(
        run, netsim::ping_source_address(sim.config.devices[0], run.destination));
    return all.substr(all.find('\n') + 1);
}

std::vector<std::uint8_t> echo_request_packet(Ipv4Address destination, std::uint16_t identifier,
                                              std::uint16_t sequence) {
    netsim::IcmpEcho echo;
    echo.identifier = identifier;
    echo.sequence = sequence;
    const std::vector<std::uint8_t> message = netsim::build_icmp_echo(echo);
    netsim::Ipv4Header header;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = IpA;
    header.destination = destination;
    Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(header, message);
    REQUIRE(packet);
    return std::move(packet.value());
}

// Delivers to A an ICMP error from R1 that quotes `quoted`.
void deliver_error_to_a(Simulation& sim, netsim::SimTime now, std::uint8_t type, std::uint8_t code,
                        std::span<const std::uint8_t> quoted) {
    netsim::IcmpError error;
    error.type = type;
    error.code = code;
    error.quoted = quoted;
    const std::vector<std::uint8_t> message = netsim::build_icmp_error(error);
    netsim::Ipv4Header header;
    header.protocol = netsim::Ipv4ProtocolIcmp;
    header.source = IpR1Eth0;
    header.destination = IpA;
    Result<std::vector<std::uint8_t>> packet = netsim::build_ipv4_packet(header, message);
    REQUIRE(packet);
    netsim::EthernetHeader ethernet;
    ethernet.destination = MacA;
    ethernet.source = MacR1Eth0;
    ethernet.ether_type = EtherTypeIpv4;
    Result<std::vector<std::uint8_t>> frame =
        netsim::build_ethernet_frame(ethernet, packet.value());
    REQUIRE(frame);
    auto& a = std::get<netsim::detail::HostState>(sim.devices[0].state);
    netsim::detail::HostActions actions;
    netsim::detail::host_receive_frame(a, sim.config.devices[0], now, 0, frame.value(), actions);
}

} // namespace

TEST_CASE("A ping with TTL 1 across a router: time exceeded from the router, every probe",
          "[ping][icmp]") {
    const Simulation sim = ping_n_from_a(one_router(), IpB, 3, 1);
    const netsim::PingRun run = run_of_a(sim);
    REQUIRE(run.probes.size() == 3);
    for (const netsim::PingProbe& probe : run.probes) {
        CHECK(probe.outcome == netsim::PingOutcome::TimeExceeded);
        CHECK(probe.error_source == IpR1Eth0);
        CHECK(probe.error_code == netsim::IcmpCodeTtlExceeded);
        CHECK(probe.outcome_time.has_value());
    }
    CHECK(netsim::finished(run));
    CHECK(probe_lines_of_a(sim, run) == "From 192.0.2.254 icmp_seq=1 Time to live exceeded\n"
                                        "From 192.0.2.254 icmp_seq=2 Time to live exceeded\n"
                                        "From 192.0.2.254 icmp_seq=3 Time to live exceeded\n");
    const std::string statistics = netsim::ping_statistics(run);
    CHECK(statistics.starts_with("\n--- 198.51.100.1 ping statistics ---\n"
                                 "3 packets transmitted, 0 received, +3 errors, 100% packet loss, "
                                 "time 2"));
    CHECK(statistics.ends_with("ms\n"));
}

TEST_CASE("A ping to a subnet with no route: destination net unreachable", "[ping][icmp]") {
    const Simulation sim = ping_n_from_a(one_router(), Unrouted, 1);
    const netsim::PingRun run = run_of_a(sim);
    REQUIRE(run.probes.size() == 1);
    CHECK(run.probes[0].outcome == netsim::PingOutcome::DestinationUnreachable);
    CHECK(run.probes[0].error_source == IpR1Eth0);
    CHECK(run.probes[0].error_code == netsim::IcmpCodeNetworkUnreachable);
    CHECK(probe_lines_of_a(sim, run) ==
          "From 192.0.2.254 icmp_seq=1 Destination Net Unreachable\n");
}

TEST_CASE("A ping to an absent host behind a router: host unreachable, three at once",
          "[ping][icmp]") {
    const Simulation sim = ping_n_from_a(one_router(), make_ipv4_address(198, 51, 100, 77), 3);
    const netsim::PingRun run = run_of_a(sim);
    REQUIRE(run.probes.size() == 3);
    netsim::SimTime earliest = run.probes[0].outcome_time.value_or(0);
    netsim::SimTime latest = earliest;
    for (const netsim::PingProbe& probe : run.probes) {
        CHECK(probe.outcome == netsim::PingOutcome::DestinationUnreachable);
        CHECK(probe.error_source == IpR1Eth0);
        CHECK(probe.error_code == netsim::IcmpCodeHostUnreachable);
        earliest = std::min(earliest, probe.outcome_time.value_or(0));
        latest = std::max(latest, probe.outcome_time.value_or(0));
    }
    // The router gave up on ARP three seconds after the first packet reached it.
    CHECK(earliest >= 3 * Second);
    CHECK(latest - earliest < netsim::Millisecond);
    CHECK(probe_lines_of_a(sim, run) ==
          "From 192.0.2.254 icmp_seq=1 Destination Host Unreachable\n"
          "From 192.0.2.254 icmp_seq=2 Destination Host Unreachable\n"
          "From 192.0.2.254 icmp_seq=3 Destination Host Unreachable\n");
}

TEST_CASE("An error that does not quote this run's waiting request is not counted",
          "[ping][icmp]") {
    const Ipv4Address nobody = make_ipv4_address(198, 51, 100, 77);
    Simulation sim = start(one_router());
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = nobody;
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 1 * Second, Unlimited); // the request waits for its reply
    const std::uint16_t identifier = run_of_a(sim).identifier;
    REQUIRE(run_of_a(sim).probes[0].outcome == netsim::PingOutcome::Waiting);

    const std::uint8_t time_exceeded = netsim::IcmpTypeTimeExceeded;
    SECTION("another identifier: another run, or another program") {
        const std::vector<std::uint8_t> quoted =
            echo_request_packet(nobody, static_cast<std::uint16_t>(identifier + 1), 1);
        deliver_error_to_a(sim, 1 * Second, time_exceeded, 0, quoted);
    }
    SECTION("another destination") {
        const std::vector<std::uint8_t> quoted = echo_request_packet(IpB, identifier, 1);
        deliver_error_to_a(sim, 1 * Second, time_exceeded, 0, quoted);
    }
    SECTION("a sequence number that was never sent") {
        const std::vector<std::uint8_t> quoted = echo_request_packet(nobody, identifier, 2);
        deliver_error_to_a(sim, 1 * Second, time_exceeded, 0, quoted);
    }
    SECTION("an echo reply, not a request") {
        std::vector<std::uint8_t> quoted = echo_request_packet(nobody, identifier, 1);
        quoted[netsim::Ipv4HeaderSize] = netsim::IcmpTypeEchoReply;
        deliver_error_to_a(sim, 1 * Second, time_exceeded, 0, quoted);
    }
    SECTION("a quote that is not even an IP header") {
        const std::vector<std::uint8_t> quoted(10, 0x45);
        deliver_error_to_a(sim, 1 * Second, time_exceeded, 0, quoted);
    }
    const netsim::PingProbe probe = run_of_a(sim).probes[0];
    CHECK(probe.outcome == netsim::PingOutcome::Waiting);
    CHECK(!probe.error_source.has_value());
}

TEST_CASE("The first error a probe gets stays; a later one or a reply changes nothing",
          "[ping][icmp]") {
    const Ipv4Address nobody = make_ipv4_address(198, 51, 100, 77);
    Simulation sim = start(one_router());
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = nobody;
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    netsim::advance_until(sim, 1 * Second, Unlimited);
    const std::uint16_t identifier = run_of_a(sim).identifier;
    const std::vector<std::uint8_t> quoted = echo_request_packet(nobody, identifier, 1);

    deliver_error_to_a(sim, 1 * Second, netsim::IcmpTypeTimeExceeded, 0, quoted);
    deliver_error_to_a(sim, 2 * Second, netsim::IcmpTypeDestinationUnreachable,
                       netsim::IcmpCodeHostUnreachable, quoted);
    const netsim::PingProbe probe = run_of_a(sim).probes[0];
    CHECK(probe.outcome == netsim::PingOutcome::TimeExceeded);
    CHECK(probe.outcome_time == 1 * Second);
    CHECK(probe.error_code == netsim::IcmpCodeTtlExceeded);
}

// --- Following a packet -----------------------------------------------------------

namespace {

// The echo requests A sent, one id per packet, in the order they left.
std::vector<netsim::PacketId> request_ids(const Simulation& sim) {
    std::vector<netsim::PacketId> ids;
    for (const Transmission& t : on_link(sim, 1)) {
        const FrameView frame = view(t);
        if (frame.echo && !frame.echo_reply) {
            ids.push_back(netsim::packet_id(t.frame).value_or(netsim::PacketId{}));
        }
    }
    return ids;
}

} // namespace

TEST_CASE("an echo request is one packet over every link it crosses", "[packet_trace]") {
    const Simulation one = ping_from_a(one_router(), IpB);
    REQUIRE(request_ids(one).size() == 1);
    const std::vector<std::size_t> across_one =
        netsim::find_packet(netsim::transmissions(one), request_ids(one)[0]);
    REQUIRE(across_one.size() == 2);
    CHECK(netsim::transmissions(one)[across_one[0]].link == LinkId{1});
    CHECK(netsim::transmissions(one)[across_one[1]].link == LinkId{2});

    const Simulation two = ping_from_a(two_routers(), IpB);
    REQUIRE(request_ids(two).size() == 1);
    CHECK(netsim::find_packet(netsim::transmissions(two), request_ids(two)[0]).size() == 3);
}

TEST_CASE("two pings send separate packets", "[packet_trace]") {
    Simulation sim = start(one_router());
    netsim::StartPing ping;
    ping.device = DeviceId{1};
    ping.destination = IpB;
    ping.count = 1;
    REQUIRE(netsim::schedule_command(sim, 0, ping));
    REQUIRE(netsim::schedule_command(sim, 1 * Second, ping));
    netsim::advance_until(sim, 20 * Second, Unlimited);

    const std::vector<netsim::PacketId> ids = request_ids(sim);
    REQUIRE(ids.size() == 2);
    CHECK(ids[0] != ids[1]);
    CHECK(netsim::find_packet(netsim::transmissions(sim), ids[0]).size() == 2);
    CHECK(netsim::find_packet(netsim::transmissions(sim), ids[1]).size() == 2);
}

TEST_CASE("a routing loop gives one hop per link crossed, and its error", "[packet_trace]") {
    NetworkConfig config = two_routers();
    const Ipv4Prefix nowhere = prefix(10, 9, 0, 0, 24);
    config.devices[1].routes.push_back(RouteConfig{nowhere, IpR2Middle});
    config.devices[3].routes.push_back(RouteConfig{nowhere, IpR1Middle});
    const Simulation sim = ping_from_a(config, make_ipv4_address(10, 9, 0, 9), 4);

    REQUIRE(request_ids(sim).size() == 1);
    const netsim::PacketId id = request_ids(sim)[0];
    const std::span<const Transmission> record = netsim::transmissions(sim);
    // TTL 4: A -> R1, then three more crossings of the middle link.
    CHECK(netsim::find_packet(record, id).size() == 4);

    // The time exceeded is another packet, which quotes this one.
    const std::vector<std::size_t> errors = netsim::find_errors_about(record, id);
    REQUIRE(!errors.empty());
    CHECK(netsim::packet_id(record[errors[0]].frame) != id);
    CHECK(netsim::find_errors_about(record, id, errors.back() + 1).empty());
}

TEST_CASE("an ARP frame carries no packet", "[packet_trace]") {
    const Simulation sim = ping_from_a(one_router(), IpB);
    const Transmission& arp = netsim::transmissions(sim)[0];
    REQUIRE(is_arp(arp));
    CHECK(!netsim::packet_id(arp.frame).has_value());
    CHECK(!netsim::quoted_packet_id(arp.frame).has_value());
}
