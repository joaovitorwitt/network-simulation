#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

constexpr MacAddress ZeroMac{};

// "pc1" (with the quotes): how messages name a device. The id is not shown:
// the editor shows names, and a student cannot see an id.
std::string describe_device(const DeviceConfig& device) {
    return "\"" + device.name + "\"";
}

// The first device with this id, or nullptr.
const DeviceConfig* device_with_id(const NetworkConfig& config, DeviceId id) {
    const auto found = std::ranges::find(config.devices, id, &DeviceConfig::id);
    return found == config.devices.end() ? nullptr : &*found;
}

// 'the cable between "pc1" and "sw1"', or "link 4" when an end names a device
// that does not exist (only a hand-edited file can).
std::string describe_link(const NetworkConfig& config, const LinkConfig& link) {
    const DeviceConfig* a = device_with_id(config, link.a.device);
    const DeviceConfig* b = device_with_id(config, link.b.device);
    if (a == nullptr || b == nullptr) {
        return "link " + std::to_string(link.id.value);
    }
    return "the cable between " + describe_device(*a) + " and " + describe_device(*b);
}

// '"pc1" eth0': a device and the name of one of its interfaces.
std::string describe_interface(const DeviceConfig& device, std::size_t index) {
    return describe_device(device) + " " + device.interfaces[index].name;
}

void add_device_problem(std::vector<Problem>& problems, ProblemKind kind, Severity severity,
                        DeviceId device, std::string message) {
    Problem problem;
    problem.kind = kind;
    problem.severity = severity;
    problem.device = device;
    problem.message = std::move(message);
    problems.push_back(std::move(problem));
}

void add_link_problem(std::vector<Problem>& problems, ProblemKind kind, LinkId link,
                      std::string message) {
    Problem problem;
    problem.kind = kind;
    problem.severity = Severity::Error; // every link problem stops the run
    problem.link = link;
    problem.message = std::move(message);
    problems.push_back(std::move(problem));
}

// The first octet of an address, which tells the special blocks apart.
std::uint32_t first_octet(Ipv4Address address) {
    return address.value >> 24U;
}

// What is wrong with an interface's address on its own, if anything: the
// blocks no interface may have (RFC 6890) and, on a subnet with room for
// hosts, its network and broadcast addresses (RFC 1122, section 3.2.1.3).
struct Ipv4AddressFault {
    ProblemKind kind = ProblemKind::Ipv4ZeroAddress;
    const char* text = "";
};

Ipv4AddressFault fault(ProblemKind kind, const char* text) {
    return Ipv4AddressFault{kind, text};
}

std::optional<Ipv4AddressFault> ipv4_address_fault(const Ipv4Prefix& prefix) {
    if (prefix.length > Ipv4MaxPrefixLength) {
        return fault(ProblemKind::Ipv4PrefixTooLong,
                     "the prefix length is more than 32; use a length from 0 to 32, such as /24");
    }
    const std::uint32_t octet = first_octet(prefix.address);
    if (prefix.address == Ipv4Address{}) {
        return fault(ProblemKind::Ipv4ZeroAddress,
                     "0.0.0.0 means \"this host\" and cannot be assigned; type an address such as "
                     "192.0.2.10/24");
    }
    if (octet == 127U) {
        return fault(ProblemKind::Ipv4LoopbackAddress,
                     "the address is in the loopback block 127.0.0.0/8, which never leaves a host; "
                     "type an address such as 192.0.2.10/24");
    }
    if (octet >= 224U && octet <= 239U) {
        return fault(ProblemKind::Ipv4MulticastAddress,
                     "the address is a multicast address (224.0.0.0/4), which names a group, not "
                     "one interface; type an address such as 192.0.2.10/24");
    }
    if (octet >= 240U) {
        return fault(ProblemKind::Ipv4ReservedAddress,
                     "the address is in the reserved block 240.0.0.0/4; type an address such as "
                     "192.0.2.10/24");
    }
    // A /31 or /32 has no network and broadcast addresses (RFC 3021).
    if (prefix.length <= 30U) {
        if (prefix.address == network_address(prefix)) {
            return fault(ProblemKind::Ipv4NetworkAddress,
                         "the address is the subnet's network address (its first one); use another "
                         "address of the subnet");
        }
        if (prefix.address == broadcast_address(prefix)) {
            return fault(ProblemKind::Ipv4BroadcastAddress,
                         "the address is the subnet's broadcast address (its last one); use "
                         "another address of the subnet");
        }
    }
    return std::nullopt;
}

void check_ipv4_address(const DeviceConfig& device, const Ipv4Prefix& prefix,
                        const std::string& where,
                        std::map<Ipv4Address, std::string>& first_with_ipv4,
                        std::vector<Problem>& problems) {
    const std::string address = to_string(prefix);
    if (const std::optional<Ipv4AddressFault> fault = ipv4_address_fault(prefix)) {
        std::string message = where + ": " + address + ": " + fault->text;
        add_device_problem(problems, fault->kind, Severity::Error, device.id, std::move(message));
        return;
    }
    // Only the address counts: 192.0.2.1/24 and 192.0.2.1/25 clash too. Both
    // would answer ARP for it, and which answer wins depends on timing.
    if (const auto [it, inserted] = first_with_ipv4.emplace(prefix.address, where); !inserted) {
        std::string message = where + ": " + it->second + " has the same IPv4 address " +
                              to_string(prefix.address) + "; give each interface its own address";
        add_device_problem(problems, ProblemKind::DuplicateIpv4Address, Severity::Warning,
                           device.id, std::move(message));
    }
}

// A gateway must be reachable directly: on the subnet of one of the device's
// interfaces (RFC 1122, section 3.3.1.1). Otherwise packets for other
// subnets fail with "network is unreachable".
void check_gateway(const DeviceConfig& device, std::vector<Problem>& problems) {
    if (!device.default_gateway.has_value()) {
        return;
    }
    const Ipv4Address gateway = *device.default_gateway;
    for (const InterfaceConfig& interface : device.interfaces) {
        // A prefix that is too long has its own problem; it contains nothing.
        if (interface.ipv4.has_value() && interface.ipv4->length <= Ipv4MaxPrefixLength &&
            contains(*interface.ipv4, gateway)) {
            return;
        }
    }
    std::string message = describe_device(device) + ": the default gateway " + to_string(gateway) +
                          " is not on the subnet of any of its interfaces; a gateway must be a "
                          "neighbor, so use an address "
                          "of the host's own subnet, or change the host's address";
    add_device_problem(problems, ProblemKind::GatewayOutsideSubnet, Severity::Warning, device.id,
                       std::move(message));
}

// A switch works below IP (Kurose and Ross, 8th ed., 6.4.3): it has no
// address of its own to send from, so it has no gateway either.
void check_switch_gateway(const DeviceConfig& device, std::vector<Problem>& problems) {
    if (device.default_gateway.has_value()) {
        add_device_problem(
            problems, ProblemKind::SwitchDefaultGateway, Severity::Error, device.id,
            describe_device(device) +
                ": a switch has no default gateway; clear it (a switch works below IP)");
    }
}

// A router works at the network layer (Kurose and Ross, 8th ed., 4.1.1): it
// routes with static routes, never with a default gateway.
void check_router_gateway(const DeviceConfig& device, std::vector<Problem>& problems) {
    if (device.default_gateway.has_value()) {
        add_device_problem(
            problems, ProblemKind::RouterDefaultGateway, Severity::Error, device.id,
            describe_device(device) +
                ": a router has no default gateway; clear it and add a route to 0.0.0.0/0 instead");
    }
}

// The interface's IPv4 settings when they have no problem of their own, or
// nullptr. Only these take part in the checks that compare subnets.
const Ipv4Prefix* sound_ipv4(const InterfaceConfig& interface) {
    if (!interface.ipv4.has_value() || ipv4_address_fault(*interface.ipv4).has_value()) {
        return nullptr;
    }
    return &*interface.ipv4;
}

// Two subnets overlap when the shorter prefix contains the other: then some
// addresses (all of the longer one) are in both.
bool subnets_overlap(const Ipv4Prefix& a, const Ipv4Prefix& b) {
    const std::uint8_t shorter = std::min(a.length, b.length);
    return contains(Ipv4Prefix{a.address, shorter}, b.address);
}

// Each interface is compared with the earlier ones; the later one of a pair
// gets the problem, once, for the first earlier interface it overlaps.
void check_router_subnets(const DeviceConfig& device, std::vector<Problem>& problems) {
    for (std::size_t j = 1; j < device.interfaces.size(); ++j) {
        const Ipv4Prefix* later = sound_ipv4(device.interfaces[j]);
        if (later == nullptr) {
            continue;
        }
        for (std::size_t i = 0; i < j; ++i) {
            const Ipv4Prefix* earlier = sound_ipv4(device.interfaces[i]);
            if (earlier == nullptr || !subnets_overlap(*earlier, *later)) {
                continue;
            }
            std::string message = describe_interface(device, j) + ": " + to_string(*later) +
                                  " overlaps " + describe_interface(device, i) + " " +
                                  to_string(*earlier) +
                                  ": a packet for an address in both subnets could leave by either "
                                  "interface, and the "
                                  "routing table cannot say which one is meant; give the two "
                                  "interfaces subnets that do "
                                  "not overlap, such as 192.0.2.0/24 and 198.51.100.0/24";
            add_device_problem(problems, ProblemKind::OverlappingRouterSubnets, Severity::Error,
                               device.id, std::move(message));
            break;
        }
    }
}

// What is wrong with the next hop of a route, if anything. It must be reached
// directly, on the subnet of an interface, and not be the router itself:
// Linux refuses both with "Nexthop has invalid gateway".
const char* next_hop_fault(const DeviceConfig& device, Ipv4Address next_hop) {
    bool connected = false;
    for (const InterfaceConfig& interface : device.interfaces) {
        const Ipv4Prefix* ipv4 = sound_ipv4(interface);
        if (ipv4 == nullptr) {
            continue;
        }
        if (ipv4->address == next_hop) {
            return "is one of the router's own addresses; use the address of the neighbor router";
        }
        connected = connected || contains(*ipv4, next_hop);
    }
    return connected ? nullptr
                     : "is not on the subnet of any of its interfaces; the next hop must be a "
                       "neighbor, so give an "
                       "interface an address in its subnet, or change the next hop";
}

// "device 3 "r" route 0 (198.51.100.0/24 via 192.0.2.1)".
std::string describe_route(const DeviceConfig& device, std::size_t k) {
    return describe_device(device) + " route " + std::to_string(k) + " (" +
           to_string(device.routes[k].destination) + " via " +
           to_string(device.routes[k].next_hop) + ")";
}

void check_routes(const DeviceConfig& device, std::vector<Problem>& problems) {
    if (device.routes.empty()) {
        return;
    }
    if (device.kind != DeviceKind::Router) {
        const char* why =
            device.kind == DeviceKind::Switch
                ? ": a switch has no static routes; remove them"
                : ": a host has no static routes; remove them and use a default gateway";
        add_device_problem(problems, ProblemKind::RoutesNotOnRouter, Severity::Error, device.id,
                           describe_device(device) + why);
        return;
    }
    // (address, length) -> the first route with that destination.
    std::map<std::pair<Ipv4Address, std::uint8_t>, std::size_t> first_with_prefix;
    for (std::size_t k = 0; k < device.routes.size(); ++k) {
        const RouteConfig& route = device.routes[k];
        const std::string where = describe_route(device, k);
        if (route.destination.length > Ipv4MaxPrefixLength) {
            add_device_problem(
                problems, ProblemKind::Ipv4PrefixTooLong, Severity::Error, device.id,
                where +
                    ": the prefix length is more than 32; use a length from 0 to 32, such as /24");
            continue;
        }
        if (route.destination.address != network_address(route.destination)) {
            // ip route says "Invalid prefix for given prefix length".
            std::string message = where + ": the destination has host bits set; the subnet is " +
                                  to_string(network_address(route.destination)) + "/" +
                                  std::to_string(unsigned{route.destination.length}) +
                                  "; type that instead";
            add_device_problem(problems, ProblemKind::RoutePrefixHostBits, Severity::Error,
                               device.id, std::move(message));
            continue;
        }
        const std::pair key{route.destination.address, route.destination.length};
        if (const auto [it, inserted] = first_with_prefix.emplace(key, k); !inserted) {
            std::string message = where + ": route " + std::to_string(it->second) +
                                  " already has the destination " + to_string(route.destination) +
                                  "; remove one of the two or change its destination";
            add_device_problem(problems, ProblemKind::DuplicateRoutePrefix, Severity::Error,
                               device.id, std::move(message));
            continue;
        }
        if (const char* fault = next_hop_fault(device, route.next_hop)) {
            add_device_problem(problems, ProblemKind::RouteNextHopNotConnected, Severity::Error,
                               device.id, where + ": the next hop " + fault);
        }
    }
}

// Everything known after the device pass that the link pass needs. std::map,
// not std::unordered_map: lookups only, but the rule is simpler to keep when
// no unordered container exists at all (ADR-0003).
struct DeviceIndex {
    // Device id -> position in config.devices of the first device with it.
    std::map<DeviceId, std::size_t> position;
};

void check_devices(const NetworkConfig& config, DeviceIndex& index,
                   std::vector<Problem>& problems) {
    std::map<std::string, DeviceId> first_with_name;
    // MAC address -> where it was first seen, for the message.
    std::map<MacAddress, std::string> first_with_mac;
    std::map<Ipv4Address, std::string> first_with_ipv4;

    for (std::size_t i = 0; i < config.devices.size(); ++i) {
        const DeviceConfig& device = config.devices[i];

        // emplace does nothing when the key is already there, and says so.
        if (!index.position.emplace(device.id, i).second) {
            std::string message = describe_device(device) + ": another device already has the id " +
                                  std::to_string(device.id.value) +
                                  "; give each device its own id in the file";
            add_device_problem(problems, ProblemKind::DuplicateDeviceId, Severity::Error, device.id,
                               std::move(message));
        }

        if (device.name.empty()) {
            std::string message = "a device (id " + std::to_string(device.id.value) +
                                  ") has no name: select it and type a name";
            add_device_problem(problems, ProblemKind::EmptyDeviceName, Severity::Error, device.id,
                               std::move(message));
        } else if (const auto [it, inserted] = first_with_name.emplace(device.name, device.id);
                   !inserted) {
            std::string message = describe_device(device) + ": another device (id " +
                                  std::to_string(it->second.value) +
                                  ") has the same name; rename one of them so that they can be "
                                  "told apart";
            add_device_problem(problems, ProblemKind::RepeatedDeviceName, Severity::Warning,
                               device.id, std::move(message));
        }

        // One problem at most per address: a zero address is reported as zero,
        // not also as multicast or as a duplicate of another zero address.
        for (std::size_t j = 0; j < device.interfaces.size(); ++j) {
            const MacAddress& mac = device.interfaces[j].mac;
            const std::string where = describe_interface(device, j);
            if (mac == ZeroMac) {
                add_device_problem(
                    problems, ProblemKind::ZeroMacAddress, Severity::Error, device.id,
                    where + ": the MAC address is all zeros; give it a unique address such as "
                            "02:00:00:00:00:01");
            } else if (is_multicast(mac)) {
                add_device_problem(
                    problems, ProblemKind::MulticastMacAddress, Severity::Error, device.id,
                    where + ": the MAC address is a multicast (group) address; the lowest bit "
                            "of its first byte must be 0, as in 02:00:00:00:00:01");
            } else if (const auto [it, inserted] = first_with_mac.emplace(mac, where); !inserted) {
                std::string message = where + ": " + it->second +
                                      " has the same MAC address; change one of them, or switches "
                                      "and ARP will confuse the two";
                add_device_problem(problems, ProblemKind::DuplicateMacAddress, Severity::Error,
                                   device.id, std::move(message));
            }
            if (const std::optional<Ipv4Prefix>& ipv4 = device.interfaces[j].ipv4) {
                if (device.kind == DeviceKind::Switch) {
                    add_device_problem(
                        problems, ProblemKind::SwitchIpv4Address, Severity::Error, device.id,
                        where + ": a switch port has no IPv4 address; clear it (a switch "
                                "works below IP)");
                } else {
                    check_ipv4_address(device, *ipv4, where, first_with_ipv4, problems);
                }
            } else if (device.kind == DeviceKind::Router) {
                add_device_problem(problems, ProblemKind::RouterInterfaceWithoutIpv4,
                                   Severity::Warning, device.id,
                                   where + ": a router interface without an IPv4 address cannot "
                                           "route; select the router and type an address for it");
            }
        }
        switch (device.kind) {
            case DeviceKind::Host:
                check_gateway(device, problems);
                break;
            case DeviceKind::Switch:
                check_switch_gateway(device, problems);
                break;
            case DeviceKind::Router:
                check_router_subnets(device, problems);
                check_router_gateway(device, problems);
                break;
        }
        check_routes(device, problems);
    }
}

// Checks one end of a link. Returns the device the end is on when the end is
// valid, or nullptr after reporting why it is not.
const DeviceConfig* check_endpoint(const NetworkConfig& config, const DeviceIndex& index,
                                   const LinkConfig& link, const std::string& link_name,
                                   const LinkEndpoint& end, const char* end_name,
                                   std::vector<Problem>& problems) {
    const std::string where = link_name + ", end " + end_name;
    const auto found = index.position.find(end.device);
    if (found == index.position.end()) {
        std::string message = where + ": there is no device " + std::to_string(end.device.value) +
                              "; connect the cable to a device that exists";
        add_link_problem(problems, ProblemKind::MissingDevice, link.id, std::move(message));
        return nullptr;
    }
    const DeviceConfig& device = config.devices[found->second];
    if (end.interface_index >= device.interfaces.size()) {
        std::string message = where + ": " + describe_device(device) + " has no interface " +
                              std::to_string(end.interface_index) + " (it has " +
                              std::to_string(device.interfaces.size()) +
                              "); connect the cable to one of them";
        add_link_problem(problems, ProblemKind::MissingInterface, link.id, std::move(message));
        return nullptr;
    }
    return &device;
}

// (device id, interface index) -> the link that uses that interface.
using InterfaceUse = std::map<std::pair<DeviceId, std::uint32_t>, LinkId>;

// Records that the link uses the interface at this end, or reports that an
// earlier link already does.
void claim_interface(const LinkConfig& link, const std::string& link_name, const LinkEndpoint& end,
                     const DeviceConfig& device, InterfaceUse& link_on_interface,
                     std::vector<Problem>& problems) {
    const bool inserted =
        link_on_interface.emplace(std::pair{end.device, end.interface_index}, link.id).second;
    if (!inserted) {
        std::string message = link_name + ": " + describe_interface(device, end.interface_index) +
                              " is already used by another cable; an interface takes one cable, so "
                              "remove one of the two";
        add_link_problem(problems, ProblemKind::InterfaceAlreadyLinked, link.id,
                         std::move(message));
    }
}

// A link with no error of its own, by the positions of its devices in
// config.devices.
struct SoundLink {
    LinkId id;
    std::size_t device_a = 0;
    std::size_t device_b = 0;
    std::uint32_t interface_a = 0;
    std::uint32_t interface_b = 0;
};

// Checks every link and returns those with no error, in list order.
std::vector<SoundLink> check_links(const NetworkConfig& config, const DeviceIndex& index,
                                   std::vector<Problem>& problems) {
    std::map<LinkId, std::size_t> first_with_id;
    InterfaceUse link_on_interface;
    std::vector<SoundLink> sound;

    for (std::size_t i = 0; i < config.links.size(); ++i) {
        const LinkConfig& link = config.links[i];
        const std::size_t problems_before = problems.size();
        const std::string link_name = describe_link(config, link);

        if (!first_with_id.emplace(link.id, i).second) {
            std::string message = link_name + ": another link already has the id " +
                                  std::to_string(link.id.value) +
                                  "; give each link its own id in the file";
            add_link_problem(problems, ProblemKind::DuplicateLinkId, link.id, std::move(message));
        }

        const DeviceConfig* device_a =
            check_endpoint(config, index, link, link_name, link.a, "a", problems);
        const DeviceConfig* device_b =
            check_endpoint(config, index, link, link_name, link.b, "b", problems);
        if (device_a == nullptr || device_b == nullptr) {
            continue; // the use of interfaces only makes sense for valid ends
        }

        if (link.a.device == link.b.device) {
            std::string message = link_name + ": both ends are on " + describe_device(*device_a) +
                                  "; connect the cable to two different devices";
            add_link_problem(problems, ProblemKind::LinkToSameDevice, link.id, std::move(message));
            continue; // this link cannot exist, so it does not take the interfaces
        }

        claim_interface(link, link_name, link.a, *device_a, link_on_interface, problems);
        claim_interface(link, link_name, link.b, *device_b, link_on_interface, problems);
        if (problems.size() == problems_before) {
            SoundLink good;
            good.id = link.id;
            good.device_a = index.position.find(link.a.device)->second;
            good.device_b = index.position.find(link.b.device)->second;
            good.interface_a = link.a.interface_index;
            good.interface_b = link.b.interface_index;
            sound.push_back(good);
        }
    }
    return sound;
}

// --- Broadcast domains ----------------------------------------------------------

// Union-find (Cormen et al., "Introduction to Algorithms", chapter 21): each
// node points to a parent, and the nodes of one group lead to the same root.
std::size_t find_root(std::vector<std::size_t>& parent, std::size_t node) {
    while (parent[node] != node) {
        // Path halving: point to the grandparent, so later searches are short.
        parent[node] = parent[parent[node]];
        node = parent[node];
    }
    return node;
}

// An interface by the position of its device in config.devices.
struct InterfaceAt {
    std::size_t device = 0;
    std::size_t index = 0;
};

struct Domains {
    std::vector<std::vector<InterfaceAt>> members; // one list per domain
    std::vector<std::vector<std::size_t>> of;      // of[device][interface]: its domain
};

// The connected components of the graph whose nodes are the interfaces and
// whose edges are the cables and the insides of the switches.
Domains find_domains(const NetworkConfig& config, std::span<const SoundLink> links) {
    // Interface i of device d is the node first_node[d] + i.
    std::vector<std::size_t> first_node;
    std::vector<std::size_t> parent;
    for (const DeviceConfig& device : config.devices) {
        const std::size_t first = parent.size();
        first_node.push_back(first);
        for (std::size_t i = 0; i < device.interfaces.size(); ++i) {
            parent.push_back(device.kind == DeviceKind::Switch ? first : first + i);
        }
    }
    for (const SoundLink& link : links) {
        const std::size_t root_a = find_root(parent, first_node[link.device_a] + link.interface_a);
        const std::size_t root_b = find_root(parent, first_node[link.device_b] + link.interface_b);
        parent[root_b] = root_a;
    }

    // Numbered as they are first met, which gives the documented order.
    Domains domains;
    std::map<std::size_t, std::size_t> domain_of_root;
    domains.of.resize(config.devices.size());
    for (std::size_t d = 0; d < config.devices.size(); ++d) {
        for (std::size_t i = 0; i < config.devices[d].interfaces.size(); ++i) {
            const std::size_t root = find_root(parent, first_node[d] + i);
            const auto [it, inserted] = domain_of_root.emplace(root, domains.members.size());
            if (inserted) {
                domains.members.emplace_back();
            }
            domains.members[it->second].push_back(InterfaceAt{d, i});
            domains.of[d].push_back(it->second);
        }
    }
    return domains;
}

// --- Loops of switches -----------------------------------------------------------

// The switches joined so far, as a forest: a set of trees (Cormen et al.,
// "Introduction to Algorithms", chapter 21, and Sedgewick's union-find). Each
// device starts alone; a link between two trees joins them and becomes a tree
// edge; a link inside one tree closes a loop. The loop is that link plus the
// path between its ends in the tree, which is unique.
struct SwitchForest {
    std::vector<std::size_t> parent;                 // union-find: parent[i] == i at a root
    std::vector<std::vector<std::size_t>> neighbors; // tree edges, in the order they were added
};

// The devices on the tree path from `from` to `to`, both included. They are
// in the same tree. A breadth-first search in the order the neighbors were
// added: the same input always gives the same path (ADR-0003).
std::vector<std::size_t> tree_path(const SwitchForest& forest, std::size_t from, std::size_t to) {
    constexpr auto None = static_cast<std::size_t>(-1);
    std::vector<std::size_t> came_from(forest.neighbors.size(), None);
    std::vector<std::size_t> frontier{from};
    came_from[from] = from;
    for (std::size_t next = 0; next < frontier.size() && came_from[to] == None; ++next) {
        const std::size_t device = frontier[next];
        for (const std::size_t neighbor : forest.neighbors[device]) {
            if (came_from[neighbor] == None) {
                came_from[neighbor] = device;
                frontier.push_back(neighbor);
            }
        }
    }
    std::vector<std::size_t> path{to};
    while (path.back() != from) {
        path.push_back(came_from[path.back()]);
    }
    std::ranges::reverse(path);
    return path;
}

// The loop in a fixed order for the message: it starts at the device that
// comes first in the list and goes towards whichever of its two neighbors in
// the loop comes first. So a triangle reads "SW-1, SW-2 and SW-3" whichever
// link closed it.
std::vector<std::size_t> loop_in_reading_order(std::vector<std::size_t> loop) {
    std::ranges::rotate(loop, std::ranges::min_element(loop));
    if (loop.size() > 2 && loop.back() < loop[1]) {
        std::ranges::reverse(loop.begin() + 1, loop.end());
    }
    return loop;
}

// "SW-1 and SW-2", "SW-1, SW-2 and SW-3".
std::string name_list(const NetworkConfig& config, const std::vector<std::size_t>& devices) {
    std::string names;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (i > 0) {
            names += i + 1 == devices.size() ? " and " : ", ";
        }
        names += "\"" + config.devices[devices[i]].name + "\"";
    }
    return names;
}

void check_switch_loops(const NetworkConfig& config, std::span<const SoundLink> links,
                        std::vector<Problem>& problems) {
    SwitchForest forest;
    forest.parent.resize(config.devices.size());
    for (std::size_t i = 0; i < forest.parent.size(); ++i) {
        forest.parent[i] = i;
    }
    forest.neighbors.resize(config.devices.size());

    for (const SoundLink& link : links) {
        // A host does not pass frames on, so a loop through one is no loop.
        if (config.devices[link.device_a].kind != DeviceKind::Switch ||
            config.devices[link.device_b].kind != DeviceKind::Switch) {
            continue;
        }
        const std::size_t root_a = find_root(forest.parent, link.device_a);
        const std::size_t root_b = find_root(forest.parent, link.device_b);
        if (root_a != root_b) {
            forest.parent[root_b] = root_a;
            forest.neighbors[link.device_a].push_back(link.device_b);
            forest.neighbors[link.device_b].push_back(link.device_a);
            continue;
        }
        const std::vector<std::size_t> loop =
            loop_in_reading_order(tree_path(forest, link.device_a, link.device_b));
        Problem problem;
        problem.kind = ProblemKind::SwitchLoop;
        problem.severity = Severity::Warning;
        problem.link = link.id;
        problem.message = name_list(config, loop) +
                          " form a loop: without STP, a broadcast frame will circle forever "
                          "(broadcast storm); remove one of the cables of the loop";
        problems.push_back(std::move(problem));
    }
}

// --- Devices of the same network -------------------------------------------------

// The domain of an interface that has a cable (or, on a switch, ports beside
// it); nothing for an interface that is alone.
const std::vector<InterfaceAt>* cabled_domain(const Domains& domains, std::size_t device,
                                              std::size_t index) {
    const std::vector<InterfaceAt>& members = domains.members[domains.of[device][index]];
    return members.size() > 1 ? &members : nullptr;
}

// The address an interface takes part with, or nullptr: switch ports have none
// (one that does is an error).
const Ipv4Prefix* domain_ipv4(const NetworkConfig& config, const InterfaceAt& at) {
    const DeviceConfig& device = config.devices[at.device];
    return device.kind == DeviceKind::Switch ? nullptr : sound_ipv4(device.interfaces[at.index]);
}

// Compares one interface with the earlier ones: those of its own network must
// be on its subnet, those of other networks must not overlap it. At most one
// warning of each kind, naming the first interface it clashes with.
void check_interface_subnet(const NetworkConfig& config, const Domains& domains,
                            const InterfaceAt& at, std::vector<Problem>& problems) {
    const Ipv4Prefix* ipv4 = domain_ipv4(config, at);
    if (ipv4 == nullptr || cabled_domain(domains, at.device, at.index) == nullptr) {
        return;
    }
    const DeviceConfig& device = config.devices[at.device];
    bool mismatch_found = false;
    bool overlap_found = false;
    for (std::size_t d = 0; d <= at.device; ++d) {
        const std::size_t end = d == at.device ? at.index : config.devices[d].interfaces.size();
        for (std::size_t i = 0; i < end; ++i) {
            const Ipv4Prefix* other = domain_ipv4(config, InterfaceAt{d, i});
            if (other == nullptr || cabled_domain(domains, d, i) == nullptr) {
                continue;
            }
            const bool same_domain = domains.of[d][i] == domains.of[at.device][at.index];
            const std::string both =
                describe_interface(device, at.index) + ": " + to_string(*ipv4) + " and " +
                describe_interface(config.devices[d], i) + " " + to_string(*other);
            if (same_domain && !mismatch_found &&
                (ipv4->length != other->length ||
                 network_address(*ipv4) != network_address(*other))) {
                mismatch_found = true;
                add_device_problem(
                    problems, ProblemKind::SubnetMismatch, Severity::Warning, device.id,
                    both + " are on one network but on different subnets: some "
                           "packets between them will go to the gateway, or nowhere; give them "
                           "addresses of one subnet");
            }
            // Two interfaces of one router are already an error.
            const bool same_router = d == at.device && device.kind == DeviceKind::Router;
            if (!same_domain && !same_router && !overlap_found && subnets_overlap(*ipv4, *other)) {
                overlap_found = true;
                add_device_problem(problems, ProblemKind::OverlappingSubnets, Severity::Warning,
                                   device.id,
                                   both + " overlap but are on different networks: packets for "
                                          "one cannot reach the other; give each network its own "
                                          "subnet");
            }
        }
    }
}

// Who has an address that a device expects to find next to it: on the networks
// of its interfaces whose subnet contains the address.
struct Neighbor {
    bool looked = false;                   // some such interface has a cable
    bool router = false;                   // a router has the address
    std::optional<InterfaceAt> not_router; // the first host that has it
};

Neighbor find_neighbor(const NetworkConfig& config, const Domains& domains, std::size_t device,
                       Ipv4Address address) {
    Neighbor result;
    for (std::size_t i = 0; i < config.devices[device].interfaces.size(); ++i) {
        const Ipv4Prefix* ipv4 = sound_ipv4(config.devices[device].interfaces[i]);
        const std::vector<InterfaceAt>* members = cabled_domain(domains, device, i);
        if (ipv4 == nullptr || members == nullptr || !contains(*ipv4, address)) {
            continue;
        }
        result.looked = true;
        for (const InterfaceAt& at : *members) {
            const Ipv4Prefix* other = domain_ipv4(config, at);
            if (other == nullptr || other->address != address) {
                continue;
            }
            if (config.devices[at.device].kind == DeviceKind::Router) {
                result.router = true;
            } else if (!result.not_router.has_value()) {
                result.not_router = at;
            }
        }
    }
    return result;
}

// One of the two warnings about an address that should be a router's, or none.
void check_neighbor(const NetworkConfig& config, const Neighbor& neighbor, DeviceId device,
                    const std::string& what, ProblemKind not_found, ProblemKind not_router,
                    std::vector<Problem>& problems) {
    if (!neighbor.looked || neighbor.router) {
        return;
    }
    if (!neighbor.not_router.has_value()) {
        add_device_problem(problems, not_found, Severity::Warning, device,
                           what + ": nothing on that network has this address; give a router that "
                                  "address, or change it to the address of one");
        return;
    }
    const InterfaceAt& owner = *neighbor.not_router;
    add_device_problem(problems, not_router, Severity::Warning, device,
                       what + ": the address belongs to " +
                           describe_interface(config.devices[owner.device], owner.index) +
                           ", and a host does not forward packets; use the address of a router");
}

// Whether check_routes() found nothing wrong with route k.
bool route_is_sound(const DeviceConfig& device, std::size_t k) {
    const RouteConfig& route = device.routes[k];
    if (route.destination.length > Ipv4MaxPrefixLength ||
        route.destination.address != network_address(route.destination) ||
        next_hop_fault(device, route.next_hop) != nullptr) {
        return false;
    }
    const auto earlier = std::span(device.routes).first(k);
    return std::ranges::none_of(
        earlier, [&](const RouteConfig& other) { return other.destination == route.destination; });
}

void check_networks(const NetworkConfig& config, std::span<const SoundLink> links,
                    std::vector<Problem>& problems) {
    const Domains domains = find_domains(config, links);
    for (std::size_t d = 0; d < config.devices.size(); ++d) {
        const DeviceConfig& device = config.devices[d];
        for (std::size_t i = 0; i < device.interfaces.size(); ++i) {
            check_interface_subnet(config, domains, InterfaceAt{d, i}, problems);
        }
        // A gateway outside every subnet has its own warning: nothing is looked
        // up for it here.
        if (device.kind == DeviceKind::Host && device.default_gateway.has_value()) {
            const Ipv4Address gateway = *device.default_gateway;
            check_neighbor(config, find_neighbor(config, domains, d, gateway), device.id,
                           describe_device(device) + ": the default gateway " + to_string(gateway),
                           ProblemKind::GatewayNotFound, ProblemKind::GatewayNotRouter, problems);
        }
        if (device.kind != DeviceKind::Router) {
            continue;
        }
        for (std::size_t k = 0; k < device.routes.size(); ++k) {
            if (!route_is_sound(device, k)) {
                continue;
            }
            const Ipv4Address next_hop = device.routes[k].next_hop;
            check_neighbor(config, find_neighbor(config, domains, d, next_hop), device.id,
                           describe_route(device, k), ProblemKind::NextHopNotFound,
                           ProblemKind::NextHopNotRouter, problems);
        }
    }
}

} // namespace

std::vector<Problem> validate(const NetworkConfig& config) {
    std::vector<Problem> problems;
    DeviceIndex index;
    check_devices(config, index, problems);
    const std::vector<SoundLink> sound_links = check_links(config, index, problems);
    check_switch_loops(config, sound_links, problems);
    check_networks(config, sound_links, problems);
    return problems;
}

std::vector<BroadcastDomain> broadcast_domains(const NetworkConfig& config) {
    DeviceIndex index;
    for (std::size_t i = 0; i < config.devices.size(); ++i) {
        index.position.emplace(config.devices[i].id, i);
    }
    std::vector<Problem> ignored; // validate() is what reports them
    const Domains domains = find_domains(config, check_links(config, index, ignored));

    std::vector<BroadcastDomain> result;
    for (const std::vector<InterfaceAt>& members : domains.members) {
        BroadcastDomain domain;
        for (const InterfaceAt& at : members) {
            domain.push_back({config.devices[at.device].id, static_cast<std::uint32_t>(at.index)});
        }
        result.push_back(std::move(domain));
    }
    return result;
}

bool has_errors(std::span<const Problem> problems) {
    return std::ranges::any_of(
        problems, [](const Problem& problem) { return problem.severity == Severity::Error; });
}

} // namespace netsim
