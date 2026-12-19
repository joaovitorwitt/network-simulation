#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using netsim::DeviceId;
using netsim::LinkEndpoint;
using netsim::LinkId;
using netsim::Problem;
using netsim::ProblemKind;
using netsim::Result;
using netsim::validate;
using netsim::design::add_host;
using netsim::design::add_route;
using netsim::design::add_router;
using netsim::design::add_switch;
using netsim::design::connect;
using netsim::design::Document;
using netsim::design::document_from_json;
using netsim::design::document_to_json;
using netsim::design::rename_device;

namespace {

// Two hosts on 192.168.1.0/24, joined by a cable, with a gateway: the document
// stored as tests/data/designs/two-hosts.json.
Document two_hosts() {
    Document doc;
    const DeviceId pc1 = add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = add_host(doc, {160.5f, -40.25f});
    // Through the fields: the operations to set addresses come with the
    // editor's inspector (#30).
    doc.network.devices[0].interfaces[0].ipv4 =
        netsim::parse_ipv4_prefix("192.168.1.10/24").value();
    doc.network.devices[1].interfaces[0].ipv4 =
        netsim::parse_ipv4_prefix("192.168.1.20/24").value();
    doc.network.devices[0].default_gateway = netsim::parse_ipv4_address("192.168.1.1").value();
    const Result<LinkId> link = connect(doc, pc1, pc2);
    REQUIRE(link);
    return doc;
}

std::string read_text_file(const std::string& path) {
    const std::ifstream file{path, std::ios::binary};
    REQUIRE(file.is_open());
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

// The text of a document that the test knows can be written.
std::string to_json(const Document& doc) {
    Result<std::string> text = document_to_json(doc);
    REQUIRE(text);
    return text.value();
}

// The error message of loading text that the test expects to be refused.
std::string load_error(std::string_view text) {
    const Result<Document> doc = document_from_json(text, "test.json");
    REQUIRE(!doc);
    return doc ? std::string{} : doc.error().message;
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// A valid file with one link, to break in one place per test.
constexpr std::string_view ValidFile = R"({
  "format_version": 1,
  "next_device_id": 3,
  "next_link_id": 2,
  "devices": [
    {"id": 1, "kind": "host", "name": "PC-1", "position": {"x": 0, "y": 0},
     "interfaces": [{"name": "eth0", "mac": "02:00:00:00:01:00"}]},
    {"id": 2, "kind": "host", "name": "PC-2", "position": {"x": 100, "y": 0},
     "interfaces": [{"name": "eth0", "mac": "02:00:00:00:02:00"}]}
  ],
  "links": [
    {"id": 1, "a": {"device": 1, "interface": "eth0"}, "b": {"device": 2, "interface": "eth0"},
     "speed_mbps": 1000, "propagation_delay_ns": 500, "queue_capacity": 100}
  ]
})";

// ValidFile with the first occurrence of from replaced by to.
std::string valid_file_with(std::string_view from, std::string_view to) {
    std::string text{ValidFile};
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

} // namespace

TEST_CASE("a document converts to JSON and back to an equal document", "[design][json]") {
    const Document doc = two_hosts();
    const std::string text = to_json(doc);
    const Result<Document> loaded = document_from_json(text, "two-hosts.json");
    REQUIRE(loaded);
    CHECK(loaded.value() == doc);
}

TEST_CASE("the text of a document equals the stored file", "[design][json]") {
    const std::string expected =
        read_text_file(std::string{NETSIM_TEST_DATA_DIR} + "/designs/two-hosts.json");
    CHECK(to_json(two_hosts()) == expected);
}

TEST_CASE("the same document always gives the same text", "[design][json]") {
    CHECK(to_json(two_hosts()) == to_json(two_hosts()));
    const Result<Document> loaded = document_from_json(to_json(two_hosts()), "two-hosts.json");
    REQUIRE(loaded);
    CHECK(to_json(loaded.value()) == to_json(two_hosts()));
}

TEST_CASE("an empty document converts and loads", "[design][json]") {
    const Document empty;
    const Result<Document> loaded = document_from_json(to_json(empty), "empty.json");
    REQUIRE(loaded);
    CHECK(loaded.value() == empty);
}

TEST_CASE("the test file itself loads", "[design][json]") {
    const Result<Document> doc = document_from_json(ValidFile, "test.json");
    INFO((doc ? std::string{} : doc.error().message));
    CHECK(doc);
}

TEST_CASE("files that cannot be represented are refused, naming the place", "[design][json]") {
    SECTION("text that is not JSON") {
        const std::string message = load_error(R"({"format_version": 1,)");
        INFO(message);
        CHECK(contains(message, "test.json: line 1"));
    }
    SECTION("version 2") {
        const std::string message =
            load_error(valid_file_with(R"("format_version": 1)", R"("format_version": 2)"));
        INFO(message);
        CHECK(contains(message, "test.json: format_version: version 2 is not supported"));
    }
    SECTION("no version") {
        const std::string message = load_error("{}");
        INFO(message);
        CHECK(contains(message, R"(missing field "format_version")"));
    }
    SECTION("a missing devices list") {
        const std::string message =
            load_error(R"({"format_version": 1, "next_device_id": 1, "next_link_id": 1,
                           "links": []})");
        INFO(message);
        CHECK(contains(message, R"(test.json: missing field "devices")"));
    }
    SECTION("a link to device 99") {
        const std::string message = load_error(valid_file_with(
            R"("b": {"device": 2, "interface")", R"("b": {"device": 99, "interface")"));
        INFO(message);
        CHECK(contains(message, "test.json: links[0].b.device: no device has id 99"));
    }
    SECTION("a link to an interface that does not exist") {
        const std::string message =
            load_error(valid_file_with(R"("b": {"device": 2, "interface": "eth0"})",
                                       R"("b": {"device": 2, "interface": "eth7"})"));
        INFO(message);
        CHECK(contains(message, R"(links[0].b.interface: device 2 has no interface named "eth7")"));
    }
    SECTION("a repeated device id") {
        const std::string message = load_error(valid_file_with(R"({"id": 2,)", R"({"id": 1,)"));
        INFO(message);
        CHECK(contains(message, "devices[1].id: another device already has the id 1"));
    }
    SECTION("a repeated link id") {
        std::string text{ValidFile};
        const std::string link =
            R"({"id": 1, "a": {"device": 1, "interface": "eth0"}, "b": {"device": 2, "interface": "eth0"},
     "speed_mbps": 1000, "propagation_delay_ns": 500, "queue_capacity": 100})";
        const std::size_t at = text.find(link);
        REQUIRE(at != std::string::npos);
        text.replace(at, link.size(), link + ",\n    " + link);
        const std::string message = load_error(text);
        INFO(message);
        CHECK(contains(message, "links[1].id: another link already has the id 1"));
    }
    SECTION("an address with a part above 255") {
        const std::string message =
            load_error(valid_file_with(R"("mac": "02:00:00:00:01:00")",
                                       R"("mac": "02:00:00:00:01:00", "ipv4": "10.0.0.300/24")"));
        INFO(message);
        CHECK(contains(message, "devices[0].interfaces[0].ipv4: invalid IPv4 prefix"));
        CHECK(contains(message, "10.0.0.300/24"));
    }
    SECTION("a speed of 42") {
        const std::string message =
            load_error(valid_file_with(R"("speed_mbps": 1000)", R"("speed_mbps": 42)"));
        INFO(message);
        CHECK(contains(message, "links[0].speed_mbps: 42 is not a supported speed"));
    }
    SECTION("an id of 0") {
        const std::string message = load_error(valid_file_with(R"({"id": 2,)", R"({"id": 0,)"));
        INFO(message);
        CHECK(contains(message, "devices[1].id: must be between 1 and 4294967295"));
    }
    SECTION("a queue too large") {
        const std::string message = load_error(
            valid_file_with(R"("queue_capacity": 100)", R"("queue_capacity": 4294967296)"));
        INFO(message);
        CHECK(contains(message, "links[0].queue_capacity: must be between 0 and 4294967295"));
    }
    SECTION("a negative delay") {
        const std::string message = load_error(
            valid_file_with(R"("propagation_delay_ns": 500)", R"("propagation_delay_ns": -1)"));
        INFO(message);
        CHECK(contains(message, "links[0].propagation_delay_ns: must be between 0 and"));
    }
    SECTION("a delay above one second") {
        const std::string message = load_error(valid_file_with(
            R"("propagation_delay_ns": 500)", R"("propagation_delay_ns": 1000000001)"));
        INFO(message);
        CHECK(contains(message, "links[0].propagation_delay_ns: must be between 0 and 1000000000"));
    }
    SECTION("a next device id that is already in use") {
        const std::string message =
            load_error(valid_file_with(R"("next_device_id": 3)", R"("next_device_id": 2)"));
        INFO(message);
        CHECK(contains(message, "next_device_id: must be larger than every device id"));
    }
    SECTION("a next link id that is already in use") {
        const std::string message =
            load_error(valid_file_with(R"("next_link_id": 2)", R"("next_link_id": 1)"));
        INFO(message);
        CHECK(contains(message, "next_link_id: must be larger than every link id"));
    }
    SECTION("an unknown field") {
        const std::string message =
            load_error(valid_file_with(R"("name": "PC-1")", R"("nmae": "PC-1")"));
        INFO(message);
        CHECK(contains(message, R"(devices[0]: unknown field "nmae")"));
    }
    SECTION("a repeated field") {
        const std::string message =
            load_error(valid_file_with(R"("name": "PC-1")", R"("name": "PC-1", "name": "PC-9")"));
        INFO(message);
        CHECK(contains(message, R"(devices[0]: field "name" appears twice)"));
    }
    SECTION("an unknown device kind") {
        const std::string message =
            load_error(valid_file_with(R"("kind": "host")", R"("kind": "hub")"));
        INFO(message);
        CHECK(contains(message, R"(devices[0].kind: unknown device kind "hub")"));
    }
    SECTION("a bad MAC address") {
        const std::string message =
            load_error(valid_file_with(R"("mac": "02:00:00:00:01:00")", R"("mac": "02:00:00")"));
        INFO(message);
        CHECK(contains(message, "devices[0].interfaces[0].mac: invalid MAC address"));
    }
    SECTION("two interfaces with one name") {
        const std::string message = load_error(
            valid_file_with(R"("interfaces": [{"name": "eth0", "mac": "02:00:00:00:01:00"}])",
                            R"("interfaces": [{"name": "eth0", "mac": "02:00:00:00:01:00"},
                              {"name": "eth0", "mac": "02:00:00:00:01:01"}])"));
        INFO(message);
        CHECK(contains(message, "devices[0].interfaces[1]: another interface of this device"));
    }
    SECTION("a position too large for a float") {
        const std::string message = load_error(valid_file_with(R"("x": 100)", R"("x": 1e300)"));
        INFO(message);
        CHECK(contains(message, "devices[1].position.x: is too large"));
    }
    SECTION("an id with a fraction") {
        const std::string message = load_error(valid_file_with(R"({"id": 2,)", R"({"id": 2.5,)"));
        INFO(message);
        CHECK(contains(message, "devices[1].id: expected an integer"));
    }
}

TEST_CASE("a design with two equal MAC addresses loads, and validate reports it",
          "[design][json]") {
    const Result<Document> doc = document_from_json(
        valid_file_with(R"("mac": "02:00:00:00:02:00")", R"("mac": "02:00:00:00:01:00")"),
        "test.json");
    REQUIRE(doc);
    const std::vector<Problem> problems = validate(doc.value().network);
    CHECK(std::ranges::any_of(problems, [](const Problem& problem) {
        return problem.kind == ProblemKind::DuplicateMacAddress;
    }));
}

TEST_CASE("a link with both ends on one device loads, and validate reports it", "[design][json]") {
    const Result<Document> doc =
        document_from_json(valid_file_with(R"("b": {"device": 2, "interface": "eth0"})",
                                           R"("b": {"device": 1, "interface": "eth0"})"),
                           "test.json");
    REQUIRE(doc);
    const std::vector<Problem> problems = validate(doc.value().network);
    CHECK(std::ranges::any_of(problems, [](const Problem& problem) {
        return problem.kind == ProblemKind::LinkToSameDevice;
    }));
}

TEST_CASE("names with accents, quotes and emoji survive", "[design][json]") {
    Document doc = two_hosts();
    // UTF-8 written as bytes, so the test does not depend on the source file's
    // encoding: "EstaÃ§Ã£o \"A\" ðŸ–¥" and "Sala\\5 Ã§Ã£o".
    const std::string first = "Esta\xc3\xa7\xc3\xa3o \"A\" \xf0\x9f\x96\xa5";
    const std::string second = "Sala\\5 \xc3\xa7\xc3\xa3o";
    REQUIRE(rename_device(doc, DeviceId{1}, first));
    REQUIRE(rename_device(doc, DeviceId{2}, second));
    const Result<Document> loaded = document_from_json(to_json(doc), "names.json");
    REQUIRE(loaded);
    CHECK(loaded.value() == doc);
}

TEST_CASE("a document that would not read back the same is not written", "[design][json]") {
    Document doc = two_hosts();
    doc.network.devices[1].id = DeviceId{1}; // two devices with one id
    const Result<std::string> text = document_to_json(doc);
    REQUIRE(!text);
    CHECK(contains(text ? std::string{} : text.error().message, "cannot save"));
}

TEST_CASE("the examples in docs/design-format.md load", "[design][json]") {
    const std::string doc = read_text_file(std::string{NETSIM_DOCS_DIR} + "/design-format.md");
    // Every ```json block is a whole design file.
    const std::string_view open = "```json\n";
    std::size_t examples = 0;
    for (std::size_t start = doc.find(open); start != std::string::npos;
         start = doc.find(open, start + open.size())) {
        const std::size_t end = doc.find("```", start + open.size());
        REQUIRE(end != std::string::npos);
        const std::string example = doc.substr(start + open.size(), end - start - open.size());
        ++examples;
        INFO("example " << examples);

        const Result<Document> loaded = document_from_json(example, "design-format.md");
        INFO((loaded ? std::string{} : loaded.error().message));
        REQUIRE(loaded);
        // The example is written exactly as the program writes it.
        CHECK(to_json(loaded.value()) == example);
    }
    CHECK(examples == 3);
}

// --- Switches ------------------------------------------------------------------

namespace {

// examples/three-hosts-switch.json, built with the operations: PC-A, PC-B and
// PC-C on 192.0.2.0/24, each on its own port of SW-1.
Document three_hosts_and_a_switch() {
    Document doc;
    constexpr std::array<std::string_view, 3> Names = {"PC-A", "PC-B", "PC-C"};
    for (std::size_t i = 0; i < Names.size(); ++i) {
        const DeviceId host = add_host(doc, {240.0f * static_cast<float>(i), 0.0f});
        REQUIRE(rename_device(doc, host, std::string{Names[i]}));
        const auto last_byte = static_cast<std::uint8_t>(i + 1);
        const netsim::Ipv4Prefix address{netsim::make_ipv4_address(192, 0, 2, last_byte), 24};
        REQUIRE(netsim::design::set_interface_ipv4(doc, host, 0, address));
    }
    const DeviceId sw = add_switch(doc, {240.0f, 160.0f});
    for (std::uint32_t i = 0; i < 3; ++i) {
        REQUIRE(connect(doc, LinkEndpoint{DeviceId{i + 1}, 0}, LinkEndpoint{sw, i}));
    }
    return doc;
}

} // namespace

TEST_CASE("a design with a switch is saved and opened unchanged", "[design][json][switch]") {
    Document doc = three_hosts_and_a_switch();
    REQUIRE(netsim::design::set_interface_count(doc, DeviceId{4}, 12));
    const Result<Document> loaded = document_from_json(to_json(doc), "switch.json");
    REQUIRE(loaded);
    CHECK(loaded.value() == doc);
    CHECK(validate(loaded.value().network).empty());
}

TEST_CASE("examples/three-hosts-switch.json is what the operations build",
          "[design][json][switch]") {
    const std::string expected =
        read_text_file(std::string{NETSIM_EXAMPLES_DIR} + "/three-hosts-switch.json");
    CHECK(to_json(three_hosts_and_a_switch()) == expected);
}

TEST_CASE("switch settings a switch cannot have are refused", "[design][json][switch]") {
    const std::string text = to_json(three_hosts_and_a_switch());
    const std::size_t switch_start = text.find(R"("kind": "switch")");
    REQUIRE(switch_start != std::string::npos);
    // The text with the first `from` inside the switch's entry replaced by `to`.
    const auto with = [&text, switch_start](std::string_view from, std::string_view to) {
        std::string changed = text;
        const std::size_t at = changed.find(from, switch_start);
        REQUIRE(at != std::string::npos);
        changed.replace(at, from.size(), to);
        return changed;
    };

    SECTION("an address on a port") {
        const std::string message =
            load_error(with(R"("mac": "02:00:00:00:04:01")",
                            R"("mac": "02:00:00:00:04:01", "ipv4": "192.0.2.9/24")"));
        INFO(message);
        CHECK(
            contains(message, "devices[3].interfaces[1].ipv4: a switch port has no IPv4 address"));
    }
    SECTION("a default gateway") {
        const std::string message = load_error(
            with(R"("name": "SW-1",)", R"("name": "SW-1", "default_gateway": "192.0.2.254",)"));
        INFO(message);
        CHECK(contains(message, "devices[3].default_gateway: a switch has no default gateway"));
    }
    SECTION("an unknown kind names the ones this version knows") {
        const std::string message = load_error(with(R"("kind": "switch")", R"("kind": "hub")"));
        INFO(message);
        CHECK(contains(message,
                       R"(devices[3].kind: unknown device kind "hub" (this version knows "host")"));
    }
}

TEST_CASE("a switch with too few or too many ports is refused", "[design][json][switch]") {
    // Such a switch can only be made through the fields. The writer reads its
    // own text back, so the reader's message comes out of document_to_json.
    Document doc = three_hosts_and_a_switch();
    netsim::DeviceConfig& sw = doc.network.devices[3];
    doc.network.links.clear();

    SECTION("one port") {
        sw.interfaces.resize(1);
        const Result<std::string> text = document_to_json(doc);
        REQUIRE(!text);
        const std::string message = text ? std::string{} : text.error().message;
        INFO(message);
        CHECK(contains(message, "devices[3].interfaces: a switch has from 2 to 48 ports, not 1"));
    }
    SECTION("49 ports") {
        while (sw.interfaces.size() < 49) {
            const auto index = static_cast<std::uint32_t>(sw.interfaces.size());
            netsim::InterfaceConfig port;
            port.name = "port" + std::to_string(index + 1);
            port.mac = netsim::design::interface_mac(sw.id, index);
            sw.interfaces.push_back(port);
        }
        const Result<std::string> text = document_to_json(doc);
        REQUIRE(!text);
        const std::string message = text ? std::string{} : text.error().message;
        INFO(message);
        CHECK(contains(message, "a switch has from 2 to 48 ports, not 49"));
    }
}

// --- Routers -------------------------------------------------------------------

namespace {

// The scenario of docs/roadmap.md, PC-A - SW-1 - R-1 - SW-2 - PC-B, on two
// subnets, plus one static route so the file has one. Stored as
// tests/data/designs/version-1-scenario.json.
Document version_1_scenario() {
    Document doc;
    const DeviceId pc_a = add_host(doc, {0.0f, 0.0f});
    const DeviceId sw_1 = add_switch(doc, {200.0f, 0.0f});
    const DeviceId router = add_router(doc, {400.0f, 0.0f});
    const DeviceId sw_2 = add_switch(doc, {600.0f, 0.0f});
    const DeviceId pc_b = add_host(doc, {800.0f, 0.0f});
    REQUIRE(rename_device(doc, pc_a, "PC-A"));
    REQUIRE(rename_device(doc, pc_b, "PC-B"));

    const auto address = [&](DeviceId device, std::uint32_t index, std::string_view text) {
        REQUIRE(netsim::design::set_interface_ipv4(doc, device, index,
                                                   netsim::parse_ipv4_prefix(text).value()));
    };
    address(pc_a, 0, "192.0.2.10/24");
    address(router, 0, "192.0.2.1/24");
    address(router, 1, "198.51.100.1/24");
    address(pc_b, 0, "198.51.100.10/24");
    REQUIRE(
        netsim::design::set_default_gateway(doc, pc_a, netsim::make_ipv4_address(192, 0, 2, 1)));
    REQUIRE(
        netsim::design::set_default_gateway(doc, pc_b, netsim::make_ipv4_address(198, 51, 100, 1)));
    REQUIRE(add_route(doc, router, "203.0.113.0/24", "198.51.100.254"));

    REQUIRE(connect(doc, LinkEndpoint{pc_a, 0}, LinkEndpoint{sw_1, 0}));
    REQUIRE(connect(doc, LinkEndpoint{sw_1, 1}, LinkEndpoint{router, 0}));
    REQUIRE(connect(doc, LinkEndpoint{router, 1}, LinkEndpoint{sw_2, 0}));
    REQUIRE(connect(doc, LinkEndpoint{sw_2, 1}, LinkEndpoint{pc_b, 0}));
    return doc;
}

// The message of loading text, which must be refused.
std::string refusal(const std::string& text) {
    const Result<Document> loaded = document_from_json(text, "lab.json");
    REQUIRE_FALSE(loaded);
    return loaded ? std::string{} : loaded.error().message;
}

// text with the first `from` replaced by `to`.
std::string replaced(std::string text, std::string_view from, std::string_view to) {
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

} // namespace

TEST_CASE("the version 1 scenario is saved and opened unchanged", "[design][json][router]") {
    const Document doc = version_1_scenario();
    const std::string expected =
        read_text_file(std::string{NETSIM_TEST_DATA_DIR} + "/designs/version-1-scenario.json");
    CHECK(to_json(doc) == expected);
    const Result<Document> loaded = document_from_json(expected, "scenario.json");
    REQUIRE(loaded);
    CHECK(loaded.value() == doc);
    CHECK_FALSE(netsim::has_errors(validate(loaded.value().network)));
}

TEST_CASE("router settings a file cannot have are refused", "[design][json][router]") {
    const std::string text = to_json(version_1_scenario());

    // Routes on a host, and on a switch.
    CHECK(contains(refusal(replaced(text, R"("kind": "router")", R"("kind": "host")")),
                   "only a router has routes"));
    CHECK(
        contains(refusal(replaced(text, R"("name": "PC-A",)", R"("name": "PC-A", "routes": [],)")),
                 "devices[0].routes: only a router has routes"));
    CHECK(
        contains(refusal(replaced(text, R"("name": "SW-1",)", R"("name": "SW-1", "routes": [],)")),
                 "devices[1].routes: only a router has routes"));

    CHECK(contains(refusal(replaced(text, R"("name": "R-1",)",
                                    R"("name": "R-1", "default_gateway": "192.0.2.10",)")),
                   "devices[2].default_gateway: a router has no default gateway"));
    CHECK(contains(refusal(replaced(text, R"("destination")", R"("metric": 1, "destination")")),
                   "devices[2].routes[0]: unknown field \"metric\""));
    CHECK(contains(refusal(replaced(text, "203.0.113.0/24", "203.0.113.0/33")),
                   "devices[2].routes[0].destination:"));
    CHECK(contains(refusal(replaced(text, "198.51.100.254", "198.51.100")),
                   "devices[2].routes[0].next_hop:"));
}

TEST_CASE("a router with too few or too many interfaces is refused", "[design][json][router]") {
    Document doc;
    add_router(doc, {0.0f, 0.0f});
    doc.network.devices[0].interfaces.pop_back();
    const Result<std::string> one = document_to_json(doc);
    REQUIRE_FALSE(one);
    CHECK(contains(one.error().message, "a router has from 2 to 16 interfaces, not 1"));

    for (std::uint32_t index = 1; index < 17; ++index) {
        doc.network.devices[0].interfaces.push_back({
            "eth" + std::to_string(index),
            netsim::design::interface_mac(DeviceId{1}, index),
            std::nullopt,
        });
    }
    const Result<std::string> many = document_to_json(doc);
    REQUIRE_FALSE(many);
    CHECK(contains(many.error().message, "interfaces, not 17"));
}
