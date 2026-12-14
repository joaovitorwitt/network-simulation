#include <netsim/arp.hpp>
#include <netsim/assert.hpp>
#include <netsim/ethernet.hpp>
#include <netsim/host.hpp>
#include <netsim/ipv4.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstdint>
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

std::optional<NextHop> next_hop(const DeviceConfig& config, Ipv4Address destination) {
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

// Whether a received packet is for this host: one of its addresses on any
// interface (RFC 1122, section 3.3.4.2, the "weak" host model Linux uses),
// the limited broadcast 255.255.255.255, or the broadcast address of one of
// its subnets.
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

// --- Sending --------------------------------------------------------------------

void send_frame(const DeviceConfig& config, std::uint32_t interface_index,
                const MacAddress& destination, std::uint16_t ether_type,
                std::span<const std::uint8_t> payload, HostActions& actions) {
    EthernetHeader header;
    header.destination = destination;
    header.source = config.interfaces[interface_index].mac;
    header.ether_type = ether_type;
    Result<std::vector<std::uint8_t>> frame = build_ethernet_frame(header, payload);
    // The payload is an ARP packet or an IPv4 packet of at most 1500 bytes.
    NETSIM_CORE_ASSERT(frame.has_value(), "a host built a frame that does not fit");
    if (frame) {
        actions.frames.push_back(FrameToSend{interface_index, std::move(frame.value())});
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
    for (const std::vector<std::uint8_t>& packet : resolution->waiting) {
        send_frame(config, interface_index, mac, EtherTypeIpv4, packet, actions);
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
void receive_arp(HostState& host, const DeviceConfig& config, SimTime now,
                 std::uint32_t interface_index, std::span<const std::uint8_t> payload,
                 HostActions& actions) {
    const Result<ArpPacket> parsed = parse_arp_packet(payload);
    if (!parsed) {
        return;
    }
    const ArpPacket& arp = parsed.value();
    const Ipv4Prefix* own = interface_ipv4(config, interface_index);
    const bool for_us = own != nullptr && arp.target_ip == own->address;
    const bool known = find_item(host.arp_cache, interface_index, arp.sender_ip) != nullptr;

    if (arp.sender_ip != Ipv4Address{} && (known || for_us)) {
        learn(host, now, config, interface_index, arp.sender_ip, arp.sender_mac, actions);
    }
    if (!for_us || arp.operation != ArpOperationRequest) {
        return;
    }
    const MacAddress& own_mac = config.interfaces[interface_index].mac;
    const ArpPacket reply{ArpOperationReply, own_mac, own->address, arp.sender_mac, arp.sender_ip};
    send_frame(config, interface_index, arp.sender_mac, EtherTypeArp, build_arp_packet(reply),
               actions);
}

void receive_ipv4(HostState& host, const DeviceConfig& config,
                  std::span<const std::uint8_t> payload) {
    const Result<Ipv4Packet> parsed = parse_ipv4_packet(payload);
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
        // Passed on to ICMP, which answers echo requests from #24 on.
        ++host.counters.ipv4_delivered;
        return;
    }
    ++host.counters.ipv4_unknown_protocol;
}

// --- Timers ---------------------------------------------------------------------

// Three requests went unanswered: every waiting packet fails.
void give_up(HostState& host, std::vector<Resolution>::iterator resolution,
             const DeviceConfig& config, SimTime now, HostActions& actions) {
    for (const std::vector<std::uint8_t>& packet : resolution->waiting) {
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
        actions.failures.push_back(std::move(failure));
    }
    host.resolutions.erase(resolution);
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
                    Ipv4Address destination, std::uint8_t protocol,
                    std::span<const std::uint8_t> payload, HostActions& actions) {
    const std::optional<NextHop> hop = next_hop(config, destination);
    if (!hop.has_value()) {
        SendFailure failure;
        failure.time = now;
        failure.device = config.id;
        failure.destination = destination;
        failure.protocol = protocol;
        failure.payload.assign(payload.begin(), payload.end());
        failure.reason = SendFailureReason::NetworkUnreachable;
        actions.failures.push_back(std::move(failure));
        return;
    }
    const Ipv4Prefix* source = interface_ipv4(config, hop->interface_index);
    if (source == nullptr) {
        return; // cannot happen: next_hop() only picks interfaces with an address
    }

    Ipv4Header header;
    header.identification = host.next_identification;
    header.protocol = protocol;
    header.source = source->address;
    header.destination = destination;
    Result<std::vector<std::uint8_t>> packet = build_ipv4_packet(header, payload);
    NETSIM_CORE_ASSERT(packet.has_value(), "schedule_command lets only small payloads through");
    if (!packet) {
        return;
    }
    // Wraps from 65535 to 0, as the 16-bit field does.
    host.next_identification = static_cast<std::uint16_t>(host.next_identification + 1U);

    if (const ArpEntry* entry = find_item(host.arp_cache, hop->interface_index, hop->address)) {
        send_frame(config, hop->interface_index, entry->mac, EtherTypeIpv4, packet.value(),
                   actions);
        return;
    }
    if (Resolution* resolution = find_item(host.resolutions, hop->interface_index, hop->address)) {
        // Already asking: wait with the others. Linux drops the oldest when the
        // queue is full (net.ipv4.neigh.*.unres_qlen).
        if (resolution->waiting.size() == ArpMaxWaitingPackets) {
            resolution->waiting.pop_front();
            ++host.counters.arp_waiting_dropped;
        }
        resolution->waiting.push_back(std::move(packet.value()));
        return;
    }
    Resolution resolution;
    resolution.number = host.next_resolution_number++;
    resolution.interface_index = hop->interface_index;
    resolution.address = hop->address;
    resolution.waiting.push_back(std::move(packet.value()));
    const auto it = host.resolutions.insert(
        position(host.resolutions, hop->interface_index, hop->address), std::move(resolution));
    send_arp_request(*it, config, now, actions);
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
        receive_ipv4(host, config, ethernet.payload);
    }
    // Other EtherTypes (such as test frames) have no protocol here.
}

void host_timer(HostState& host, const DeviceConfig& config, SimTime now, const HostTimer& timer,
                HostActions& actions) {
    if (const auto* retry = std::get_if<ArpRetryTimer>(&timer)) {
        on_retry(host, config, now, *retry, actions);
    } else if (const auto* expiry = std::get_if<ArpExpiryTimer>(&timer)) {
        on_expiry(host, *expiry);
    }
}

} // namespace netsim::detail
