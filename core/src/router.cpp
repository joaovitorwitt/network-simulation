#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/router.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <tuple>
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

} // namespace netsim
