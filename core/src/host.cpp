#include <netsim/arp.hpp>
#include <netsim/assert.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/icmp.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/router.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace netsim::detail {

namespace {

// --- Sorted tables --------------------------------------------------------------

// The ARP cache and the resolutions are sorted by (interface, address), so a
// lookup is a binary search and the order never depends on memory (ADR-0003).
template <typename Item>
auto position(std::vector<Item>& items, std::uint32_t interface_index, Ipv4Address address) {
    const auto key = [](const Item& item) { return std::pair{item.interface_index, item.address}; };
    return std::ranges::lower_bound(items, std::pair{interface_index, address}, std::ranges::less{},
                                    key);
}

// The item with this key, or nullptr.
template <typename Item>
Item* find_item(std::vector<Item>& items, std::uint32_t interface_index, Ipv4Address address) {
    const auto it = position(items, interface_index, address);
    if (it == items.end() || it->interface_index != interface_index || it->address != address) {
        return nullptr;
    }
    return &*it;
}

// --- Addresses --------------------------------------------------------------------

// An interface's IPv4 settings, when it has valid ones. validate() reports a
// prefix longer than 32 as an error, so a running network never has one; the
// check keeps mask() from asserting if a bug lets one through.
const Ipv4Prefix* interface_ipv4(const DeviceConfig& config, std::uint32_t interface_index) {
    const std::optional<Ipv4Prefix>& ipv4 = config.interfaces[interface_index].ipv4;
    if (!ipv4.has_value() || ipv4->length > Ipv4MaxPrefixLength) {
        return nullptr;
    }
    return &*ipv4;
}

// Where a packet goes next: an interface and the address whose MAC address
// the frame needs.
struct NextHop {
    std::uint32_t interface_index = 0;
    Ipv4Address address;
};

// RFC 1122, section 3.3.1.1: "If the destination is on a connected network,
// the datagram is sent directly to the destination host; otherwise, it has to
// be routed to a gateway on a connected network." The first interface whose
// subnet matches wins, so the choice is the same on every run.
std::optional<std::uint32_t> interface_for(const DeviceConfig& config, Ipv4Address address) {
    for (std::uint32_t i = 0; i < config.interfaces.size(); ++i) {
        const Ipv4Prefix* ipv4 = interface_ipv4(config, i);
        if (ipv4 != nullptr && contains(*ipv4, address)) {
            return i;
        }
    }
    return std::nullopt;
}

// A router looks the destination up in its routing table instead
// (router.hpp): the longest matching prefix, and for a static route its next
// hop rather than the destination.
std::optional<NextHop> router_next_hop(const DeviceConfig& config, Ipv4Address destination) {
    const std::optional<Route> route = lookup_route(routing_table(config), destination);
    if (!route.has_value()) {
        return std::nullopt;
    }
    return NextHop{route->interface_index, route->next_hop.value_or(destination)};
}

std::optional<NextHop> next_hop(const DeviceConfig& config, Ipv4Address destination) {
    if (config.kind == DeviceKind::Router) {
        return router_next_hop(config, destination);
    }
    if (const std::optional<std::uint32_t> direct = interface_for(config, destination)) {
        return NextHop{*direct, destination};
    }
    if (config.default_gateway.has_value()) {
        const Ipv4Address gateway = *config.default_gateway;
        if (const std::optional<std::uint32_t> via = interface_for(config, gateway)) {
            return NextHop{*via, gateway};
        }
    }
    return std::nullopt;
}

} // namespace

bool is_for_host(const DeviceConfig& config, Ipv4Address destination) {
    constexpr Ipv4Address LimitedBroadcast{0xFFFF'FFFFU};
    if (destination == LimitedBroadcast) {
        return true;
    }
    for (std::uint32_t i = 0; i < config.interfaces.size(); ++i) {
        const Ipv4Prefix* ipv4 = interface_ipv4(config, i);
        if (ipv4 == nullptr) {
            continue;
        }
        if (destination == ipv4->address) {
            return true;
        }
        if (ipv4->length <= 30U && destination == broadcast_address(*ipv4)) {
            return true;
        }
    }
    return false;
}

namespace {

// Whether the address is one of the host's own: a packet to it stays inside.
bool is_own_address(const DeviceConfig& config, Ipv4Address address) {
    for (std::uint32_t i = 0; i < config.interfaces.size(); ++i) {
        const Ipv4Prefix* ipv4 = interface_ipv4(config, i);
        if (ipv4 != nullptr && ipv4->address == address) {
            return true;
        }
    }
    return false;
}

// A packet the host could not send: reported to the simulation, and to the
// host's pings in case it was one of their requests.
void report_failure(HostState& host, SendFailure failure, HostActions& actions) {
    ping_send_failed(host, failure);
    actions.failures.push_back(std::move(failure));
}

// --- Sending --------------------------------------------------------------------

void send_frame(const DeviceConfig& config, std::uint32_t interface_index,
                const MacAddress& destination, std::uint16_t ether_type,
                std::span<const std::uint8_t> payload, HostActions& actions,
                std::optional<std::uint64_t> decision = std::nullopt) {
    EthernetHeader header;
    header.destination = destination;
    header.source = config.interfaces[interface_index].mac;
    header.ether_type = ether_type;
    Result<std::vector<std::uint8_t>> frame = build_ethernet_frame(header, payload);
    // The payload is an ARP packet or an IPv4 packet of at most 1500 bytes.
    NETSIM_CORE_ASSERT(frame.has_value(), "a host built a frame that does not fit");
    if (frame) {
        actions.frames.push_back(FrameToSend{interface_index, std::move(frame.value()), decision});
    }
}

// Asks, by broadcast, who has the address, and sets the timer for the next try.
void send_arp_request(Resolution& resolution, const DeviceConfig& config, SimTime now,
                      HostActions& actions) {
    const Ipv4Prefix* own = interface_ipv4(config, resolution.interface_index);
    NETSIM_CORE_ASSERT(own != nullptr, "ARP was started on an interface with no address");
    if (own == nullptr) {
        return;
    }
    const MacAddress& own_mac = config.interfaces[resolution.interface_index].mac;
    const ArpPacket request = make_arp_request(own_mac, own->address, resolution.address);
    send_frame(config, resolution.interface_index, BroadcastMac, EtherTypeArp,
               build_arp_packet(request), actions);
    ++resolution.requests_sent;
    const ArpRetryTimer retry{resolution.number, resolution.requests_sent};
    actions.timers.push_back(TimerToSet{now + ArpRetryInterval, retry});
}

// The payload of a packet this host built itself: after the 20-byte header.
std::span<const std::uint8_t> own_payload(std::span<const std::uint8_t> packet) {
    return packet.subspan(Ipv4HeaderSize);
}

// Adds an entry to the ARP cache, or updates it, and sends whatever was
// waiting for the address.
void learn(HostState& host, SimTime now, const DeviceConfig& config, std::uint32_t interface_index,
           Ipv4Address address, const MacAddress& mac, HostActions& actions) {
    const ArpEntry entry{interface_index, address, mac, now};
    if (ArpEntry* known = find_item(host.arp_cache, interface_index, address)) {
        *known = entry;
    } else {
        host.arp_cache.insert(position(host.arp_cache, interface_index, address), entry);
    }
    const ArpExpiryTimer expiry{interface_index, address, now};
    actions.timers.push_back(TimerToSet{now + ArpEntryLifetime, expiry});

    const auto resolution = position(host.resolutions, interface_index, address);
    if (resolution == host.resolutions.end() || resolution->interface_index != interface_index ||
        resolution->address != address) {
        return;
    }
    for (const WaitingPacket& waiting : resolution->waiting) {
        send_frame(config, interface_index, mac, EtherTypeIpv4, waiting.packet, actions,
                   waiting.decision);
    }
    // Its retry timer finds no resolution with its number, and does nothing.
    host.resolutions.erase(resolution);
}

// --- Receiving ------------------------------------------------------------------

// RFC 826, "Packet Reception", for Ethernet and IPv4 (parse_arp_packet has
// already checked the hardware and protocol types):
//
//     Merge_flag := false
//     If the sender's protocol address is in my table, update its hardware
//         address and set Merge_flag to true.
//     Am I the target protocol address?
//     Yes: If Merge_flag is false, add the sender to the table.
//          Is the opcode REQUEST? (NOW look at the opcode!!)
//          Yes: reply, from my addresses, to the sender.
//
// Updating and adding both come down to learn(). A sender address of 0.0.0.0
// (an "ARP probe", RFC 5227) is not learned: it belongs to no one yet.
//
// "My" protocol address is the receiving interface's for a host. A router
// answers for any of its addresses on any interface, as Linux does with its
// default arp_ignore = 0 (router.hpp); the reply always carries the MAC
// address of the interface the request came in on.
void receive_arp(HostState& host, const DeviceConfig& config, SimTime now,
                 std::uint32_t interface_index, std::span<const std::uint8_t> payload,
                 HostActions& actions) {
    const Result<ArpPacket> parsed = parse_arp_packet(payload);
    if (!parsed) {
        return;
    }
    const ArpPacket& arp = parsed.value();
    const Ipv4Prefix* own = interface_ipv4(config, interface_index);
    const bool for_us = config.kind == DeviceKind::Router
                            ? is_own_address(config, arp.target_ip)
                            : own != nullptr && arp.target_ip == own->address;
    const bool known = find_item(host.arp_cache, interface_index, arp.sender_ip) != nullptr;

    if (arp.sender_ip != Ipv4Address{} && (known || for_us)) {
        learn(host, now, config, interface_index, arp.sender_ip, arp.sender_mac, actions);
    }
    if (!for_us || arp.operation != ArpOperationRequest) {
        return;
    }
    const MacAddress& own_mac = config.interfaces[interface_index].mac;
    // For a host, target_ip is the interface's own address.
    const ArpPacket reply{ArpOperationReply, own_mac, arp.target_ip, arp.sender_mac, arp.sender_ip};
    send_frame(config, interface_index, arp.sender_mac, EtherTypeArp, build_arp_packet(reply),
               actions);
}

// Whether a request from this address can be answered. RFC 1122, section
// 3.2.1.3: a source address is never 0.0.0.0 (except while a host learns its
// own), a broadcast or a multicast address.
bool is_unicast_source(const DeviceConfig& config, Ipv4Address source) {
    constexpr Ipv4Prefix Multicast{Ipv4Address{0xE000'0000U}, 4}; // 224.0.0.0/4
    if (source == Ipv4Address{} || contains(Multicast, source)) {
        return false;
    }
    return !is_for_host(config, source) || is_own_address(config, source);
}

// RFC 1122, section 3.2.2.6: the reply carries the request's identifier,
// sequence number and data, from the address the request was sent to. A
// request to a broadcast address gets no reply (Linux's default).
void receive_echo_request(HostState& host, const DeviceConfig& config, SimTime now,
                          const Ipv4Header& header, const IcmpEcho& request, HostActions& actions) {
    if (!is_own_address(config, header.destination) || !is_unicast_source(config, header.source)) {
        return;
    }
    IcmpEcho reply = request;
    reply.is_reply = true;
    const std::vector<std::uint8_t> message = build_icmp_echo(reply);

    OutgoingIpv4 packet;
    packet.destination = header.source;
    packet.protocol = Ipv4ProtocolIcmp;
    packet.source = header.destination;
    packet.payload = message;
    ++host.counters.icmp_echo_replies_sent;
    host_send_ipv4(host, config, now, packet, actions);
}

void receive_icmp(HostState& host, const DeviceConfig& config, SimTime now,
                  const Ipv4Packet& packet, HostActions& actions) {
    const Result<IcmpMessage> message = parse_icmp_message(packet.payload);
    if (!message) {
        ++host.counters.icmp_invalid;
        return;
    }
    const Result<IcmpEcho> echo = parse_icmp_echo(message.value());
    const Ipv4Header& header = packet.received.header;
    if (!echo) {
        // Destination unreachable and time exceeded: they may answer a ping.
        const Result<IcmpError> error = parse_icmp_error(message.value());
        if (error) {
            ping_icmp_error(host, now, header.source, error.value());
        }
        return;
    }
    if (echo.value().is_reply) {
        ping_echo_reply(host, now, echo.value(), header.ttl);
    } else {
        receive_echo_request(host, config, now, header, echo.value(), actions);
    }
}

// link_broadcast: the packet came in a frame sent to a broadcast or multicast
// MAC address.
void receive_ipv4(HostState& host, const DeviceConfig& config, SimTime now,
                  std::span<const std::uint8_t> bytes, bool link_broadcast, HostActions& actions) {
    const Result<Ipv4Packet> parsed = parse_ipv4_packet(bytes);
    if (!parsed) {
        ++host.counters.ipv4_invalid;
        return;
    }
    const Ipv4Header& header = parsed.value().received.header;
    if (!is_for_host(config, header.destination)) {
        ++host.counters.ipv4_not_for_us; // hosts never forward
        return;
    }
    if (header.protocol == Ipv4ProtocolIcmp) {
        ++host.counters.ipv4_delivered;
        receive_icmp(host, config, now, parsed.value(), actions);
        return;
    }
    ++host.counters.ipv4_unknown_protocol;
    // Linux has TCP and UDP: it would answer with a reset or a port
    // unreachable, which come with those protocols. Anything else it does not
    // know, and says so (RFC 1122, 3.2.2.1).
    if (header.protocol == Ipv4ProtocolTcp || header.protocol == Ipv4ProtocolUdp) {
        return;
    }
    const std::size_t total_length = parsed.value().received.total_length;
    host_send_icmp_error(host, config, now, bytes.first(total_length), link_broadcast,
                         IcmpTypeDestinationUnreachable, IcmpCodeProtocolUnreachable, actions);
}

// --- Timers ---------------------------------------------------------------------

// Three requests went unanswered: every waiting packet fails. A packet the
// device sent is reported as a failure; one a router was forwarding goes back
// to the simulation by its decision.
//
// A forwarded packet also gets an ICMP host unreachable back to its sender,
// one per packet, as Linux sends them (arp_error_report). Linux quotes the
// packet as it was waiting, with its TTL already decremented, and so do we.
void give_up(HostState& host, std::vector<Resolution>::iterator resolution,
             const DeviceConfig& config, SimTime now, HostActions& actions) {
    // Taken out first: sending an error can start a new resolution, which
    // would move the others in the vector.
    const std::deque<WaitingPacket> all_waiting = std::move(resolution->waiting);
    host.resolutions.erase(resolution);
    for (const WaitingPacket& waiting : all_waiting) {
        if (waiting.decision.has_value()) {
            const bool sent = host_send_icmp_error(host, config, now, waiting.packet, false,
                                                   IcmpTypeDestinationUnreachable,
                                                   IcmpCodeHostUnreachable, actions);
            actions.unreachable_forwards.push_back(FailedForward{*waiting.decision, sent});
            continue;
        }
        const std::vector<std::uint8_t>& packet = waiting.packet;
        const Result<ReceivedIpv4Header> header = read_ipv4_header(packet);
        if (!header) {
            continue; // cannot happen: the host built the packet
        }
        SendFailure failure;
        failure.time = now;
        failure.device = config.id;
        failure.destination = header.value().header.destination;
        failure.protocol = header.value().header.protocol;
        const std::span<const std::uint8_t> data = own_payload(packet);
        failure.payload.assign(data.begin(), data.end());
        failure.reason = SendFailureReason::HostUnreachable;
        report_failure(host, std::move(failure), actions);
    }
}

void on_retry(HostState& host, const DeviceConfig& config, SimTime now, const ArpRetryTimer& timer,
              HostActions& actions) {
    const auto resolution =
        std::ranges::find(host.resolutions, timer.resolution, &Resolution::number);
    if (resolution == host.resolutions.end() || resolution->requests_sent != timer.requests_sent) {
        return; // resolved meanwhile: nothing to do
    }
    if (resolution->requests_sent < ArpMaxRequests) {
        send_arp_request(*resolution, config, now, actions);
        return;
    }
    give_up(host, resolution, config, now, actions);
}

void on_expiry(HostState& host, const ArpExpiryTimer& timer) {
    const auto entry = position(host.arp_cache, timer.interface_index, timer.address);
    if (entry == host.arp_cache.end() || entry->interface_index != timer.interface_index ||
        entry->address != timer.address || entry->confirmed_at != timer.confirmed_at) {
        return; // confirmed again since: a later timer is set for it
    }
    host.arp_cache.erase(entry);
}

} // namespace

void host_send_ipv4(HostState& host, const DeviceConfig& config, SimTime now,
                    const OutgoingIpv4& packet, HostActions& actions) {
    // A packet to the host itself needs no route, no ARP and no cable.
    const bool local = is_own_address(config, packet.destination);
    std::optional<NextHop> hop;
    if (!local) {
        hop = next_hop(config, packet.destination);
        if (!hop.has_value()) {
            SendFailure failure;
            failure.time = now;
            failure.device = config.id;
            failure.destination = packet.destination;
            failure.protocol = packet.protocol;
            failure.payload.assign(packet.payload.begin(), packet.payload.end());
            failure.reason = SendFailureReason::NetworkUnreachable;
            report_failure(host, std::move(failure), actions);
            return;
        }
    }

    // Linux sends a packet to itself from the same address.
    Ipv4Address source = packet.destination;
    if (packet.source.has_value()) {
        source = *packet.source;
    } else if (hop.has_value()) {
        const Ipv4Prefix* own = interface_ipv4(config, hop->interface_index);
        if (own == nullptr) {
            return; // cannot happen: next_hop() only picks interfaces with an address
        }
        source = own->address;
    }

    Ipv4Header header;
    header.identification = host.next_identification;
    header.dont_fragment = packet.dont_fragment;
    header.dscp_ecn = packet.dscp_ecn;
    header.ttl = packet.ttl;
    header.protocol = packet.protocol;
    header.source = source;
    header.destination = packet.destination;
    Result<std::vector<std::uint8_t>> bytes = build_ipv4_packet(header, packet.payload);
    NETSIM_CORE_ASSERT(bytes.has_value(), "schedule_command lets only small payloads through");
    if (!bytes) {
        return;
    }
    // Wraps from 65535 to 0, as the 16-bit field does.
    host.next_identification = static_cast<std::uint16_t>(host.next_identification + 1U);

    if (!hop.has_value()) {
        actions.timers.push_back(TimerToSet{now, LocalDelivery{std::move(bytes.value())}});
        return;
    }
    host_send_to_next_hop(host, config, now, hop->interface_index, hop->address,
                          WaitingPacket{std::move(bytes.value()), std::nullopt}, actions);
}

void host_send_to_next_hop(HostState& host, const DeviceConfig& config, SimTime now,
                           std::uint32_t interface_index, Ipv4Address next_hop,
                           WaitingPacket packet, HostActions& actions) {
    if (const ArpEntry* entry = find_item(host.arp_cache, interface_index, next_hop)) {
        send_frame(config, interface_index, entry->mac, EtherTypeIpv4, packet.packet, actions,
                   packet.decision);
        return;
    }
    if (Resolution* resolution = find_item(host.resolutions, interface_index, next_hop)) {
        // Already asking: wait with the others. Linux drops the oldest when the
        // queue is full (net.ipv4.neigh.*.unres_qlen).
        if (resolution->waiting.size() == ArpMaxWaitingPackets) {
            resolution->waiting.pop_front();
            ++host.counters.arp_waiting_dropped;
        }
        resolution->waiting.push_back(std::move(packet));
        return;
    }
    Resolution resolution;
    resolution.number = host.next_resolution_number++;
    resolution.interface_index = interface_index;
    resolution.address = next_hop;
    resolution.waiting.push_back(std::move(packet));
    const auto it = host.resolutions.insert(position(host.resolutions, interface_index, next_hop),
                                            std::move(resolution));
    send_arp_request(*it, config, now, actions);
}

bool may_send_icmp_error(const DeviceConfig& config, std::span<const std::uint8_t> packet,
                         bool link_broadcast) {
    constexpr Ipv4Prefix Multicast{Ipv4Address{0xE000'0000U}, 4}; // 224.0.0.0/4
    constexpr Ipv4Prefix Loopback{Ipv4Address{0x7F00'0000U}, 8};  // 127.0.0.0/8
    constexpr Ipv4Address LimitedBroadcast{0xFFFF'FFFFU};

    const Result<Ipv4Packet> parsed = parse_ipv4_packet(packet);
    if (!parsed || link_broadcast) {
        return false;
    }
    const Ipv4Header& header = parsed.value().received.header;
    if (header.fragment_offset != 0) {
        return false;
    }
    // About an ICMP error, or a message whose type cannot be read: Linux
    // gives up on both.
    if (header.protocol == Ipv4ProtocolIcmp) {
        const std::span<const std::uint8_t> icmp = parsed.value().payload;
        if (icmp.empty() || is_icmp_error_type(icmp[0])) {
            return false;
        }
    }
    // Sent to many: the limited broadcast, a subnet's broadcast or a group.
    // is_for_host() is true for an own address too, which is fine.
    if (contains(Multicast, header.destination) ||
        (is_for_host(config, header.destination) && !is_own_address(config, header.destination))) {
        return false;
    }
    // From no single host.
    const Ipv4Address source = header.source;
    if (source == Ipv4Address{} || source == LimitedBroadcast || contains(Loopback, source) ||
        contains(Multicast, source)) {
        return false;
    }
    return !is_for_host(config, source) || is_own_address(config, source);
}

bool host_send_icmp_error(HostState& host, const DeviceConfig& config, SimTime now,
                          std::span<const std::uint8_t> packet, bool link_broadcast,
                          std::uint8_t type, std::uint8_t code, HostActions& actions) {
    if (!may_send_icmp_error(config, packet, link_broadcast)) {
        return false;
    }
    const Result<Ipv4Packet> parsed = parse_ipv4_packet(packet);
    if (!parsed) {
        return false; // cannot happen: may_send_icmp_error() parsed it
    }
    const ReceivedIpv4Header& received = parsed.value().received;
    IcmpError error;
    error.type = type;
    error.code = code;
    error.quoted = packet.first(received.total_length); // without padding
    const std::vector<std::uint8_t> message = build_icmp_error(error);

    // Linux keeps the original's TOS bits (RT_TOS, mask 0x1e) under the
    // precedence bits 110 of "internetwork control".
    constexpr unsigned InternetworkControl = 0xC0U;
    constexpr unsigned TosBits = 0x1EU;

    OutgoingIpv4 outgoing;
    outgoing.destination = received.header.source;
    outgoing.protocol = Ipv4ProtocolIcmp;
    outgoing.ttl = Ipv4DefaultTtl;
    outgoing.dscp_ecn =
        static_cast<std::uint8_t>(InternetworkControl | (received.header.dscp_ecn & TosBits));
    if (is_own_address(config, received.header.destination)) {
        outgoing.source = received.header.destination;
    }
    outgoing.payload = message;
    ++host.counters.icmp_errors_sent;
    host_send_ipv4(host, config, now, outgoing, actions);
    return true;
}

void host_receive_frame(HostState& host, const DeviceConfig& config, SimTime now,
                        std::uint32_t interface_index, std::span<const std::uint8_t> frame,
                        HostActions& actions) {
    const Result<EthernetFrame> parsed = parse_ethernet_frame(frame);
    if (!parsed) {
        return;
    }
    const EthernetFrame& ethernet = parsed.value();
    if (ethernet.header.ether_type == EtherTypeArp) {
        receive_arp(host, config, now, interface_index, ethernet.payload, actions);
    } else if (ethernet.header.ether_type == EtherTypeIpv4) {
        receive_ipv4(host, config, now, ethernet.payload, is_multicast(ethernet.header.destination),
                     actions);
    }
    // Other EtherTypes (such as test frames) have no protocol here.
}

void host_timer(HostState& host, const DeviceConfig& config, SimTime now, const HostTimer& timer,
                HostActions& actions) {
    if (const auto* retry = std::get_if<ArpRetryTimer>(&timer)) {
        on_retry(host, config, now, *retry, actions);
    } else if (const auto* expiry = std::get_if<ArpExpiryTimer>(&timer)) {
        on_expiry(host, *expiry);
    } else if (const auto* send = std::get_if<PingSendTimer>(&timer)) {
        ping_on_send_timer(host, config, now, *send, actions);
    } else if (const auto* timeout = std::get_if<PingTimeoutTimer>(&timer)) {
        ping_on_timeout(host, now, *timeout);
    } else if (const auto* local = std::get_if<LocalDelivery>(&timer)) {
        receive_ipv4(host, config, now, local->packet, false, actions);
    }
}

} // namespace netsim::detail
