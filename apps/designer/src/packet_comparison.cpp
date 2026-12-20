#include "packet_comparison.hpp"

#include <netsim/dissect.hpp>
#include <netsim/network_config.hpp>
#include <netsim/simulation.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "run_session.hpp"

namespace netsim::designer {

namespace {

// Where each node is in its tree: its label after its parents' labels.
std::vector<std::string> node_paths(const Dissection& dissection) {
    std::vector<std::string> paths;
    paths.reserve(dissection.nodes.size());
    std::vector<std::string> parents; // one per depth
    for (const DissectionNode& node : dissection.nodes) {
        parents.resize(node.depth);
        std::string path;
        for (const std::string& parent : parents) {
            path += parent;
            path += '/';
        }
        path += node.label;
        paths.push_back(std::move(path));
        parents.push_back(node.label);
    }
    return paths;
}

bool has_parts(const Dissection& dissection, std::size_t index) {
    return (index + 1 < dissection.nodes.size()) &&
           (dissection.nodes[index + 1].depth > dissection.nodes[index].depth);
}

ComparedRow row_of(const DissectionNode& node) {
    ComparedRow row;
    row.depth = node.depth;
    row.label = node.label;
    return row;
}

bool is_router(const NetworkConfig& config, DeviceId device) {
    const auto found = std::ranges::find(config.devices, device, &DeviceConfig::id);
    return (found != config.devices.end()) && (found->kind == DeviceKind::Router);
}

} // namespace

std::vector<ComparedRow> compare_dissections(const Dissection& first, const Dissection& second) {
    const std::vector<std::string> first_paths = node_paths(first);
    const std::vector<std::string> second_paths = node_paths(second);
    std::vector<ComparedRow> rows;
    rows.reserve(first.nodes.size());
    // The nodes of `second` before this one already have their row.
    std::size_t next = 0;
    const auto add_second_only = [&](std::size_t end) {
        for (; next < end; ++next) {
            ComparedRow row = row_of(second.nodes[next]);
            row.second = second.nodes[next].value;
            row.differs = !has_parts(second, next);
            rows.push_back(std::move(row));
        }
    };
    for (std::size_t i = 0; i < first.nodes.size(); ++i) {
        ComparedRow row = row_of(first.nodes[i]);
        row.first = first.nodes[i].value;
        std::size_t match = next;
        while ((match < second_paths.size()) && (second_paths[match] != first_paths[i])) {
            ++match;
        }
        if (match == second_paths.size()) {
            row.differs = !has_parts(first, i);
        } else {
            add_second_only(match);
            row.second = second.nodes[match].value;
            row.differs =
                !has_parts(first, i) && !has_parts(second, match) && (row.first != row.second);
            next = match + 1;
        }
        rows.push_back(std::move(row));
    }
    add_second_only(second.nodes.size());
    return rows;
}

bool byte_differs(std::span<const std::uint8_t> frame, std::span<const std::uint8_t> other,
                  std::size_t at) {
    return (at >= other.size()) || (at >= frame.size()) || (frame[at] != other[at]);
}

std::pair<std::size_t, std::size_t> default_hops(const Simulation& simulation,
                                                 std::span<const std::size_t> hops) {
    const std::span<const Transmission> record = transmissions(simulation);
    for (std::size_t sent = 1; sent < hops.size(); ++sent) {
        const DeviceId router = record[hops[sent]].sender;
        if (!is_router(simulation.config, router)) {
            continue;
        }
        for (std::size_t before = sent; before > 0; --before) {
            if (receiver(simulation, record[hops[before - 1]]) == router) {
                return {before - 1, sent};
            }
        }
    }
    return {0, (hops.size() > 1) ? std::size_t{1} : std::size_t{0}};
}

} // namespace netsim::designer
