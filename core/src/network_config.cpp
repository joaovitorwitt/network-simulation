#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim {

namespace {

constexpr MacAddress ZeroMac{};

// "device 3 "pc1"": how messages name a device.
std::string describe_device(const DeviceConfig& device) {
    return "device " + std::to_string(device.id.value) + " \"" + device.name + "\"";
}

std::string describe_link(const LinkConfig& link) {
    return "link " + std::to_string(link.id.value);
}

// "device 3 "pc1" interface 0 "eth0"".
std::string describe_interface(const DeviceConfig& device, std::size_t index) {
    return describe_device(device) + " interface " + std::to_string(index) + " \"" +
           device.interfaces[index].name + "\"";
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

    for (std::size_t i = 0; i < config.devices.size(); ++i) {
        const DeviceConfig& device = config.devices[i];

        // emplace does nothing when the key is already there, and says so.
        if (!index.position.emplace(device.id, i).second) {
            std::string message = describe_device(device) + ": another device already has id " +
                                  std::to_string(device.id.value);
            add_device_problem(problems, ProblemKind::DuplicateDeviceId, Severity::Error, device.id,
                               std::move(message));
        }

        if (device.name.empty()) {
            std::string message = describe_device(device) + ": the name is empty";
            add_device_problem(problems, ProblemKind::EmptyDeviceName, Severity::Error, device.id,
                               std::move(message));
        } else if (const auto [it, inserted] = first_with_name.emplace(device.name, device.id);
                   !inserted) {
            std::string message = describe_device(device) + ": device " +
                                  std::to_string(it->second.value) + " has the same name";
            add_device_problem(problems, ProblemKind::RepeatedDeviceName, Severity::Warning,
                               device.id, std::move(message));
        }

        // One problem at most per address: a zero address is reported as zero,
        // not also as multicast or as a duplicate of another zero address.
        for (std::size_t j = 0; j < device.interfaces.size(); ++j) {
            const MacAddress& mac = device.interfaces[j].mac;
            const std::string where = describe_interface(device, j);
            if (mac == ZeroMac) {
                add_device_problem(problems, ProblemKind::ZeroMacAddress, Severity::Error,
                                   device.id, where + ": the MAC address is all zeros");
            } else if (is_multicast(mac)) {
                add_device_problem(problems, ProblemKind::MulticastMacAddress, Severity::Error,
                                   device.id,
                                   where + ": the MAC address is a multicast (group) address");
            } else if (const auto [it, inserted] = first_with_mac.emplace(mac, where); !inserted) {
                std::string message = where + ": " + it->second + " has the same MAC address";
                add_device_problem(problems, ProblemKind::DuplicateMacAddress, Severity::Error,
                                   device.id, std::move(message));
            }
        }
    }
}

// Checks one end of a link. Returns the device the end is on when the end is
// valid, or nullptr after reporting why it is not.
const DeviceConfig* check_endpoint(const NetworkConfig& config, const DeviceIndex& index,
                                   const LinkConfig& link, const LinkEndpoint& end,
                                   const char* end_name, std::vector<Problem>& problems) {
    const std::string where = describe_link(link) + " end " + end_name;
    const auto found = index.position.find(end.device);
    if (found == index.position.end()) {
        std::string message = where + ": there is no device " + std::to_string(end.device.value);
        add_link_problem(problems, ProblemKind::MissingDevice, link.id, std::move(message));
        return nullptr;
    }
    const DeviceConfig& device = config.devices[found->second];
    if (end.interface_index >= device.interfaces.size()) {
        std::string message = where + ": " + describe_device(device) + " has no interface " +
                              std::to_string(end.interface_index) + " (it has " +
                              std::to_string(device.interfaces.size()) + ")";
        add_link_problem(problems, ProblemKind::MissingInterface, link.id, std::move(message));
        return nullptr;
    }
    return &device;
}

// (device id, interface index) -> the link that uses that interface.
using InterfaceUse = std::map<std::pair<DeviceId, std::uint32_t>, LinkId>;

// Records that the link uses the interface at this end, or reports that an
// earlier link already does.
void claim_interface(const LinkConfig& link, const LinkEndpoint& end, const DeviceConfig& device,
                     InterfaceUse& link_on_interface, std::vector<Problem>& problems) {
    const auto [it, inserted] =
        link_on_interface.emplace(std::pair{end.device, end.interface_index}, link.id);
    if (!inserted) {
        std::string message = describe_link(link) + ": " +
                              describe_interface(device, end.interface_index) +
                              " is already used by link " + std::to_string(it->second.value);
        add_link_problem(problems, ProblemKind::InterfaceAlreadyLinked, link.id,
                         std::move(message));
    }
}

void check_links(const NetworkConfig& config, const DeviceIndex& index,
                 std::vector<Problem>& problems) {
    std::map<LinkId, std::size_t> first_with_id;
    InterfaceUse link_on_interface;

    for (std::size_t i = 0; i < config.links.size(); ++i) {
        const LinkConfig& link = config.links[i];

        if (!first_with_id.emplace(link.id, i).second) {
            std::string message = describe_link(link) + ": another link already has id " +
                                  std::to_string(link.id.value);
            add_link_problem(problems, ProblemKind::DuplicateLinkId, link.id, std::move(message));
        }

        const DeviceConfig* device_a = check_endpoint(config, index, link, link.a, "a", problems);
        const DeviceConfig* device_b = check_endpoint(config, index, link, link.b, "b", problems);
        if (device_a == nullptr || device_b == nullptr) {
            continue; // the use of interfaces only makes sense for valid ends
        }

        if (link.a.device == link.b.device) {
            std::string message =
                describe_link(link) + ": both ends are on " + describe_device(*device_a);
            add_link_problem(problems, ProblemKind::LinkToSameDevice, link.id, std::move(message));
            continue; // this link cannot exist, so it does not take the interfaces
        }

        claim_interface(link, link.a, *device_a, link_on_interface, problems);
        claim_interface(link, link.b, *device_b, link_on_interface, problems);
    }
}

} // namespace

std::vector<Problem> validate(const NetworkConfig& config) {
    std::vector<Problem> problems;
    DeviceIndex index;
    check_devices(config, index, problems);
    check_links(config, index, problems);
    return problems;
}

bool has_errors(std::span<const Problem> problems) {
    return std::ranges::any_of(
        problems, [](const Problem& problem) { return problem.severity == Severity::Error; });
}

} // namespace netsim
