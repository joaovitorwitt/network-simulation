#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <set>

using netsim::DefaultLinkSpeed;
using netsim::DefaultPropagationDelay;
using netsim::DefaultQueueCapacity;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::LinkConfig;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::Result;
using netsim::validate;
using netsim::design::add_host;
using netsim::design::connect;
using netsim::design::Document;
using netsim::design::find_device;
using netsim::design::find_link;
using netsim::design::interface_mac;
using netsim::design::link_at;
using netsim::design::move_device;
using netsim::design::Position;
using netsim::design::remove_device;
using netsim::design::remove_link;
using netsim::design::rename_device;

namespace {

// Two hosts, PC-1 (id 1) and PC-2 (id 2), joined by link 1.
Document two_connected_hosts() {
    Document doc;
    const DeviceId pc1 = add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = add_host(doc, {100.0f, 0.0f});
    const Result<LinkId> link = connect(doc, pc1, pc2);
    REQUIRE(link);
    return doc;
}

const DeviceConfig& device(const Document& doc, DeviceId id) {
    const DeviceConfig* found = find_device(doc, id);
    REQUIRE(found != nullptr);
    return *found;
}

} // namespace

TEST_CASE("a new host has a name, one interface and a position", "[design]") {
    Document doc;
    const DeviceId id = add_host(doc, {12.5f, -3.0f});

    CHECK(id == DeviceId{1});
    const DeviceConfig& host = device(doc, id);
    CHECK(host.kind == DeviceKind::Host);
    CHECK(host.name == "PC-1");
    REQUIRE(host.interfaces.size() == 1);
    CHECK(host.interfaces[0].name == "eth0");
    CHECK(host.interfaces[0].mac == MacAddress{{0x02, 0x00, 0x00, 0x00, 0x01, 0x00}});
    CHECK(doc.positions.at(id) == Position{12.5f, -3.0f});

    CHECK(add_host(doc, {}) == DeviceId{2});
    CHECK(device(doc, DeviceId{2}).name == "PC-2");
}

TEST_CASE("two connected hosts make a valid network", "[design]") {
    const Document doc = two_connected_hosts();

    CHECK(validate(doc.network).empty());

    REQUIRE(doc.network.links.size() == 1);
    const LinkConfig& link = doc.network.links[0];
    CHECK(link.id == LinkId{1});
    CHECK(link.a.device == DeviceId{1});
    CHECK(link.a.interface_index == 0);
    CHECK(link.b.device == DeviceId{2});
    CHECK(link.b.interface_index == 0);
    CHECK(link.speed == DefaultLinkSpeed);
    CHECK(link.propagation_delay == DefaultPropagationDelay);
    CHECK(link.queue_capacity == DefaultQueueCapacity);
    CHECK(link_at(doc, DeviceId{1}, 0) == &link);
    CHECK(link_at(doc, DeviceId{2}, 0) == &link);
}

TEST_CASE("removing a connected host removes its link and frees the other end", "[design]") {
    Document doc = two_connected_hosts();

    REQUIRE(remove_device(doc, DeviceId{1}));

    CHECK(find_device(doc, DeviceId{1}) == nullptr);
    CHECK(!doc.positions.contains(DeviceId{1}));
    CHECK(doc.network.links.empty());
    CHECK(link_at(doc, DeviceId{2}, 0) == nullptr);

    // The free interface can take a new link.
    const DeviceId pc3 = add_host(doc, {});
    CHECK(connect(doc, DeviceId{2}, pc3));
    CHECK(validate(doc.network).empty());
}

TEST_CASE("connecting to a host whose only interface is in use fails", "[design]") {
    Document doc = two_connected_hosts();
    const DeviceId pc3 = add_host(doc, {});
    const Document before = doc;

    const Result<LinkId> link = connect(doc, pc3, DeviceId{1});

    REQUIRE(!link);
    CHECK(link.error().message == "cannot connect \"PC-1\": all its interfaces are in use");
    CHECK(doc == before);
}

TEST_CASE("connect fails for missing devices and for a device and itself", "[design]") {
    Document doc;
    const DeviceId pc1 = add_host(doc, {});
    const Document before = doc;

    const Result<LinkId> missing = connect(doc, pc1, DeviceId{7});
    REQUIRE(!missing);
    CHECK(missing.error().message == "cannot connect device 7: it does not exist");

    const Result<LinkId> itself = connect(doc, pc1, pc1);
    REQUIRE(!itself);
    CHECK(itself.error().message == "cannot connect \"PC-1\" to itself");

    CHECK(doc == before);
}

TEST_CASE("ids are never reused, but names are", "[design]") {
    Document doc;
    const DeviceId first = add_host(doc, {});
    REQUIRE(remove_device(doc, first));
    const DeviceId second = add_host(doc, {});

    CHECK(second != first);
    CHECK(second == DeviceId{2});
    CHECK(device(doc, second).name == "PC-1");
    // The address follows the id, so it is new too.
    CHECK(device(doc, second).interfaces[0].mac == interface_mac(DeviceId{2}, 0));

    // Links too.
    const DeviceId other = add_host(doc, {});
    const Result<LinkId> link1 = connect(doc, second, other);
    REQUIRE(link1);
    REQUIRE(remove_link(doc, link1.value()));
    const Result<LinkId> link2 = connect(doc, second, other);
    REQUIRE(link2);
    CHECK(link2.value() == LinkId{2});
}

TEST_CASE("a new host takes the first free name", "[design]") {
    Document doc;
    add_host(doc, {});                      // PC-1
    const DeviceId pc2 = add_host(doc, {}); // PC-2
    add_host(doc, {});                      // PC-3
    REQUIRE(remove_device(doc, pc2));

    CHECK(device(doc, add_host(doc, {})).name == "PC-2");
    CHECK(device(doc, add_host(doc, {})).name == "PC-4");
}

TEST_CASE("300 hosts have different unicast, locally administered addresses", "[design]") {
    Document doc;
    for (int i = 0; i < 300; ++i) {
        add_host(doc, {});
    }

    std::set<MacAddress> seen;
    for (const DeviceConfig& host : doc.network.devices) {
        const MacAddress mac = host.interfaces[0].mac;
        CHECK(!netsim::is_multicast(mac));
        CHECK((unsigned{mac.bytes[0]} & 0x02U) != 0); // U/L bit: locally administered
        seen.insert(mac);
    }
    CHECK(seen.size() == 300);
    CHECK(validate(doc.network).empty());
}

TEST_CASE("interface_mac follows the documented layout", "[design]") {
    CHECK(interface_mac(DeviceId{1}, 0) == MacAddress{{0x02, 0x00, 0x00, 0x00, 0x01, 0x00}});
    CHECK(interface_mac(DeviceId{300}, 0) == MacAddress{{0x02, 0x00, 0x00, 0x01, 0x2C, 0x00}});
    CHECK(interface_mac(DeviceId{0x0A0B0C0D}, 255) ==
          MacAddress{{0x02, 0x0A, 0x0B, 0x0C, 0x0D, 0xFF}});
}

TEST_CASE("the same steps give the same document", "[design]") {
    const Document a = two_connected_hosts();
    const Document b = two_connected_hosts();
    CHECK(a == b);
}

TEST_CASE("move_device changes only the position", "[design]") {
    Document doc = two_connected_hosts();
    const netsim::NetworkConfig network = doc.network;

    REQUIRE(move_device(doc, DeviceId{2}, {-40.0f, 80.0f}));

    CHECK(doc.positions.at(DeviceId{2}) == Position{-40.0f, 80.0f});
    CHECK(doc.network == network);

    const Document before = doc;
    const Result<void> missing = move_device(doc, DeviceId{9}, {});
    REQUIRE(!missing);
    CHECK(missing.error().message == "cannot move device 9: it does not exist");
    CHECK(doc == before);
}

TEST_CASE("rename_device checks the new name", "[design]") {
    Document doc = two_connected_hosts();

    REQUIRE(rename_device(doc, DeviceId{1}, "web-server"));
    CHECK(device(doc, DeviceId{1}).name == "web-server");
    // Renaming to the current name is not a clash with itself.
    CHECK(rename_device(doc, DeviceId{1}, "web-server"));

    const Document before = doc;

    const Result<void> empty = rename_device(doc, DeviceId{1}, "");
    REQUIRE(!empty);
    CHECK(empty.error().message == "cannot rename device 1: the name is empty");

    const Result<void> taken = rename_device(doc, DeviceId{1}, "PC-2");
    REQUIRE(!taken);
    CHECK(taken.error().message ==
          "cannot rename device 1 to \"PC-2\": another device has this name");

    const Result<void> missing = rename_device(doc, DeviceId{5}, "x");
    REQUIRE(!missing);
    CHECK(missing.error().message == "cannot rename device 5: it does not exist");

    CHECK(doc == before);
}

TEST_CASE("remove_link frees both interfaces", "[design]") {
    Document doc = two_connected_hosts();

    REQUIRE(remove_link(doc, LinkId{1}));

    CHECK(find_link(doc, LinkId{1}) == nullptr);
    CHECK(link_at(doc, DeviceId{1}, 0) == nullptr);
    CHECK(link_at(doc, DeviceId{2}, 0) == nullptr);
    CHECK(doc.network.devices.size() == 2);

    const Document before = doc;
    const Result<void> again = remove_link(doc, LinkId{1});
    REQUIRE(!again);
    CHECK(again.error().message == "cannot remove link 1: it does not exist");
    CHECK(doc == before);
}

TEST_CASE("remove_device fails for a missing device", "[design]") {
    Document doc = two_connected_hosts();
    const Document before = doc;

    const Result<void> missing = remove_device(doc, DeviceId{3});

    REQUIRE(!missing);
    CHECK(missing.error().message == "cannot remove device 3: it does not exist");
    CHECK(doc == before);
}

// --- Settings ------------------------------------------------------------------

TEST_CASE("an interface's address can be set and removed", "[design][settings]") {
    Document doc = two_connected_hosts();
    const netsim::Ipv4Prefix address{netsim::make_ipv4_address(192, 168, 1, 10), 24};

    SECTION("valid") {
        REQUIRE(netsim::design::set_interface_ipv4(doc, DeviceId{1}, 0, address));
        CHECK(device(doc, DeviceId{1}).interfaces[0].ipv4 == address);
        // An address the network cannot use is still stored: validate() reports it.
        const netsim::Ipv4Prefix loopback{netsim::make_ipv4_address(127, 0, 0, 1), 8};
        REQUIRE(netsim::design::set_interface_ipv4(doc, DeviceId{1}, 0, loopback));
        CHECK_FALSE(validate(doc.network).empty());
        REQUIRE(netsim::design::set_interface_ipv4(doc, DeviceId{1}, 0, std::nullopt));
        CHECK_FALSE(device(doc, DeviceId{1}).interfaces[0].ipv4.has_value());
    }
    SECTION("invalid: nothing changes") {
        const Document before = doc;
        const netsim::Ipv4Prefix too_long{netsim::make_ipv4_address(192, 168, 1, 10), 33};
        CHECK_FALSE(netsim::design::set_interface_ipv4(doc, DeviceId{1}, 0, too_long));
        CHECK_FALSE(netsim::design::set_interface_ipv4(doc, DeviceId{1}, 1, address));
        CHECK(doc == before);
    }
    SECTION("a device that does not exist") {
        const Document before = doc;
        const Result<void> result =
            netsim::design::set_interface_ipv4(doc, DeviceId{9}, 0, address);
        REQUIRE_FALSE(result);
        CHECK(result.error().message == "cannot set the address of device 9: it does not exist");
        CHECK(doc == before);
    }
}

TEST_CASE("a device's default gateway can be set and removed", "[design][settings]") {
    Document doc = two_connected_hosts();
    const netsim::Ipv4Address gateway = netsim::make_ipv4_address(192, 168, 1, 1);

    SECTION("valid") {
        REQUIRE(netsim::design::set_default_gateway(doc, DeviceId{2}, gateway));
        CHECK(device(doc, DeviceId{2}).default_gateway == gateway);
        REQUIRE(netsim::design::set_default_gateway(doc, DeviceId{2}, std::nullopt));
        CHECK_FALSE(device(doc, DeviceId{2}).default_gateway.has_value());
    }
    SECTION("a gateway outside every subnet is stored; validate() warns about it") {
        REQUIRE(netsim::design::set_default_gateway(doc, DeviceId{2}, gateway));
        CHECK_FALSE(validate(doc.network).empty());
    }
    SECTION("a device that does not exist") {
        const Document before = doc;
        CHECK_FALSE(netsim::design::set_default_gateway(doc, DeviceId{9}, gateway));
        CHECK(doc == before);
    }
}

TEST_CASE("a link's speed, delay and queue can be changed", "[design][settings]") {
    Document doc = two_connected_hosts();
    const LinkId link{1};
    using netsim::LinkSpeed;
    using netsim::Microsecond;
    using netsim::design::MaxPropagationDelay;

    SECTION("valid") {
        REQUIRE(netsim::design::set_link_speed(doc, link, LinkSpeed::Mbps10));
        REQUIRE(netsim::design::set_propagation_delay(doc, link, 5 * Microsecond));
        REQUIRE(netsim::design::set_queue_capacity(doc, link, 0));
        const LinkConfig* changed = find_link(doc, link);
        REQUIRE(changed != nullptr);
        CHECK(changed->speed == LinkSpeed::Mbps10);
        CHECK(changed->propagation_delay == 5 * Microsecond);
        CHECK(changed->queue_capacity == 0);
        REQUIRE(netsim::design::set_propagation_delay(doc, link, MaxPropagationDelay));
    }
    SECTION("invalid: nothing changes") {
        const Document before = doc;
        // A value outside the enum, as a bug or a damaged file could give: the
        // point of the test.
        // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
        const auto not_a_speed = static_cast<LinkSpeed>(42);
        const Result<void> speed = netsim::design::set_link_speed(doc, link, not_a_speed);
        REQUIRE_FALSE(speed);
        CHECK(speed.error().message ==
              "cannot set the speed of link 1 to 42 Mb/s: it must be 10, 100 or 1000");
        CHECK_FALSE(netsim::design::set_propagation_delay(doc, link, MaxPropagationDelay + 1));
        CHECK(doc == before);
    }
    SECTION("a link that does not exist") {
        const Document before = doc;
        const LinkId missing{7};
        CHECK_FALSE(netsim::design::set_link_speed(doc, missing, LinkSpeed::Mbps100));
        CHECK_FALSE(netsim::design::set_propagation_delay(doc, missing, Microsecond));
        CHECK_FALSE(netsim::design::set_queue_capacity(doc, missing, 5));
        CHECK(doc == before);
    }
}
