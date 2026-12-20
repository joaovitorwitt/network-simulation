#include <netsim/assert.hpp>
#include <netsim/bytes.hpp>
#include <netsim/checksum.hpp>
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
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace netsim {

namespace {

// Orders routes for lookup: a smaller key comes first. A longer prefix is more
// specific; RouteKind::Connected is 0, so it sorts before Static.
auto lookup_key(const Route& route) {
    return std::tuple{-int{route.destination.length}, route.kind, route.destination.address,
                      route.interface_index};
}

// Whether route `a` wins over route `b` for an address both contain.
bool preferred(const Route& a, const Route& b) {
    if (a.destination.length != b.destination.length) {
        return a.destination.length > b.destination.length;
    }
    return a.kind == RouteKind::Connected && b.kind == RouteKind::Static;
}

} // namespace

std::vector<Route> routing_table(const DeviceConfig& config) {
    std::vector<Route> connected;
    for (std::uint32_t i = 0; i < config.interfaces.size(); ++i) {
        const std::optional<Ipv4Prefix>& ipv4 = config.interfaces[i].ipv4;
        // validate() reports a prefix longer than 32 as an error.
        if (!ipv4.has_value() || ipv4->length > Ipv4MaxPrefixLength) {
            continue;
        }
        Route route;
        route.destination = Ipv4Prefix{network_address(*ipv4), ipv4->length};
        route.interface_index = i;
        route.kind = RouteKind::Connected;
        connected.push_back(route);
    }

    std::vector<Route> table = connected;
    if (config.kind == DeviceKind::Router) {
        for (const RouteConfig& configured : config.routes) {
            if (configured.destination.length > Ipv4MaxPrefixLength) {
                continue;
            }
            // The interface towards the next hop: the connected route it
            // matches, found as any other address would be.
            const std::optional<Route> via = lookup_route(connected, configured.next_hop);
            if (!via.has_value()) {
                continue;
            }
            Route route;
            route.destination = configured.destination;
            route.next_hop = configured.next_hop;
            route.interface_index = via->interface_index;
            route.kind = RouteKind::Static;
            table.push_back(route);
        }
    }
    std::ranges::stable_sort(
        table, [](const Route& a, const Route& b) { return lookup_key(a) < lookup_key(b); });
    return table;
}

std::optional<Route> lookup_route(std::span<const Route> table, Ipv4Address destination) {
    const Route* best = nullptr;
    for (const Route& route : table) {
        if (route.destination.length > Ipv4MaxPrefixLength ||
            !contains(route.destination, destination)) {
            continue;
        }
        if (best == nullptr || preferred(route, *best)) {
            best = &route;
        }
    }
    if (best == nullptr) {
        return std::nullopt;
    }
    return *best;
}

namespace detail {

namespace {

// The 16-bit word at offset 8 of the IPv4 header holds the TTL (high byte)
// and the protocol (low byte); the checksum is at offset 10.
constexpr std::size_t TtlWordOffset = 8;
constexpr std::size_t ChecksumOffset = 10;
constexpr Ipv4Prefix Multicast{Ipv4Address{0xE000'0000U}, 4}; // 224.0.0.0/4

std::uint16_t word_at(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return static_cast<std::uint16_t>((unsigned{bytes[offset]} << 8U) | bytes[offset + 1]);
}

// The checksum of the header computed from scratch, as build_ipv4_packet
// does: over the header with its checksum field taken as zero. Used only to
// check the incremental update in debug builds.
std::uint16_t recomputed_checksum(std::span<const std::uint8_t> packet, std::size_t header_size) {
    std::vector<std::uint8_t> header(packet.begin(),
                                     packet.begin() + static_cast<std::ptrdiff_t>(header_size));
    store_u16(header, ChecksumOffset, 0);
    return internet_checksum(header);
}

// Takes one from the TTL of a valid packet whose TTL is at least 2, and
// updates the header checksum without reading the rest of the header (RFC
// 1624). Real routers do it this way because it is cheaper; the result must
// be the same bytes either way.
void decrement_ttl(std::span<std::uint8_t> packet, std::size_t header_size) {
    const std::uint16_t old_word = word_at(packet, TtlWordOffset);
    packet[TtlWordOffset] = static_cast<std::uint8_t>(packet[TtlWordOffset] - 1U);
    const std::uint16_t new_word = word_at(packet, TtlWordOffset);
    const std::uint16_t checksum =
        update_internet_checksum(word_at(packet, ChecksumOffset), old_word, new_word);
    store_u16(packet, ChecksumOffset, checksum);
    NETSIM_CORE_ASSERT(recomputed_checksum(packet, header_size) == checksum,
                       "the incremental checksum differs from a full recomputation");
}

} // namespace

std::optional<RouterDecision> router_receive_frame(RouterState& router, const DeviceConfig& config,
                                                   SimTime now, std::uint32_t interface_index,
                                                   std::span<const std::uint8_t> frame,
                                                   std::uint64_t decision, HostActions& actions) {
    const Result<EthernetFrame> ethernet = parse_ethernet_frame(frame);
    if (!ethernet) {
        return std::nullopt;
    }
    // 1. ARP (and EtherTypes with no protocol here) is the endpoint's.
    if (ethernet.value().header.ether_type != EtherTypeIpv4) {
        host_receive_frame(router.endpoint, config, now, interface_index, frame, actions);
        return std::nullopt;
    }

    RouterDecision result;
    result.time = now;
    result.device = config.id;
    result.in_interface = interface_index;

    // 2. The header checks. A packet that fails them is recorded with what
    // could be read of it.
    const std::span<const std::uint8_t> bytes = ethernet.value().payload;
    const Result<Ipv4Packet> parsed = parse_ipv4_packet(bytes);
    if (!parsed) {
        if (const Result<ReceivedIpv4Header> header = read_ipv4_header(bytes)) {
            result.source = header.value().header.source;
            result.destination = header.value().header.destination;
            result.ttl_before = header.value().header.ttl;
            result.ttl_after = result.ttl_before;
        }
        result.action = RouterAction::DroppedInvalid;
        ++router.counters.dropped_invalid;
        return result;
    }
    const ReceivedIpv4Header& received = parsed.value().received;
    const Ipv4Header& header = received.header;
    result.source = header.source;
    result.destination = header.destination;
    result.ttl_before = header.ttl;
    result.ttl_after = header.ttl;
    // The packet as it arrived, without the padding of a short frame: it ends at
    // the total length. What an ICMP error quotes, and what is forwarded.
    const std::span<const std::uint8_t> original = bytes.first(received.total_length);

    // 3. For the router itself, broadcasts included: never forwarded (RFC
    // 1812, 5.3.5; Linux's default bc_forwarding = 0).
    if (is_for_host(config, header.destination)) {
        result.action = RouterAction::Delivered;
        ++router.counters.delivered;
        host_receive_frame(router.endpoint, config, now, interface_index, frame, actions);
        return result;
    }

    // 4. A frame sent to every station on the link is not a request to
    // forward (RFC 1812, 5.3.4); Linux drops any packet that did not come in
    // a frame addressed to the card itself. IP multicast needs multicast
    // routing, which version 1 does not have.
    if (is_multicast(ethernet.value().header.destination) ||
        contains(Multicast, header.destination)) {
        result.action = RouterAction::DroppedBroadcast;
        ++router.counters.dropped_broadcast;
        return result;
    }

    // 5. The route: before the TTL, as on Linux (router.hpp).
    const std::optional<Route> route = lookup_route(router.table, header.destination);
    if (!route.has_value()) {
        result.action = RouterAction::NoRoute;
        ++router.counters.no_route;
        // Step 4 let through only frames sent to this card: not a link broadcast.
        result.icmp_error_sent = host_send_icmp_error(router.endpoint, config, now, original, false,
                                                      IcmpTypeDestinationUnreachable,
                                                      IcmpCodeNetworkUnreachable, actions);
        return result;
    }
    const Ipv4Address next_hop = route->next_hop.value_or(header.destination);
    result.route = *route;
    result.next_hop = next_hop;
    result.out_interface = route->interface_index;

    // 6. A TTL of 1 would become 0 here: the packet has used up its hops.
    if (header.ttl <= 1) {
        result.action = RouterAction::TtlExpired;
        ++router.counters.ttl_expired;
        result.icmp_error_sent =
            host_send_icmp_error(router.endpoint, config, now, original, false,
                                 IcmpTypeTimeExceeded, IcmpCodeTtlExceeded, actions);
        return result;
    }

    // 7. Forward the packet as it arrived, with one hop less.
    std::vector<std::uint8_t> packet(original.begin(), original.end());
    decrement_ttl(packet, std::size_t{received.header_length} * 4U);
    result.ttl_after = static_cast<std::uint8_t>(header.ttl - 1U);
    result.action = RouterAction::Forwarded;
    ++router.counters.forwarded;
    host_send_to_next_hop(router.endpoint, config, now, route->interface_index, next_hop,
                          WaitingPacket{std::move(packet), decision}, actions);
    return result;
}

} // namespace detail

} // namespace netsim
