#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/mac_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <set>

using netsim::DefaultLinkSpeed;
using netsim::DefaultPropagationDelay;
using netsim::DefaultQueueCapacity;
using netsim::DeviceConfig;
using netsim::DeviceId;
using netsim::DeviceKind;
using netsim::LinkConfig;
using netsim::LinkEndpoint;
using netsim::LinkId;
using netsim::MacAddress;
using netsim::Result;
using netsim::validate;
using netsim::design::add_host;
using netsim::design::add_route;
using netsim::design::add_router;
using netsim::design::add_switch;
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
using netsim::design::remove_route;
using netsim::design::rename_device;
using netsim::design::set_interface_count;
using netsim::design::set_route;
using netsim::design::SwitchDefaultPortCount;
using netsim::design::SwitchMaxPortCount;
using netsim::design::SwitchMinPortCount;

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
    CHECK(
        link.error().message ==
        "cannot connect \"PC-1\": its only interface already has a cable; remove the cable first");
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
    CHECK(itself.error().message ==
          "cannot connect \"PC-1\" to itself; click a different device for the other end");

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
    CHECK(empty.error().message == "cannot rename \"web-server\": the name is empty; type a name");

    const Result<void> taken = rename_device(doc, DeviceId{1}, "PC-2");
    REQUIRE(!taken);
    CHECK(taken.error().message == "cannot rename \"web-server\" to \"PC-2\": another device has "
                                   "this name; choose a different one");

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

// --- Switches ------------------------------------------------------------------

TEST_CASE("a new switch has a name, eight ports and a position", "[design][switch]") {
    Document doc;
    add_host(doc, {});
    const DeviceId id = add_switch(doc, {50.0f, 60.0f});

    CHECK(id == DeviceId{2});
    const DeviceConfig& sw = device(doc, id);
    CHECK(sw.kind == DeviceKind::Switch);
    CHECK(sw.name == "SW-1");
    REQUIRE(sw.interfaces.size() == SwitchDefaultPortCount);
    CHECK(sw.interfaces[0].name == "port1");
    CHECK(sw.interfaces[7].name == "port8");
    for (std::uint32_t i = 0; i < SwitchDefaultPortCount; ++i) {
        CHECK(sw.interfaces[i].mac == interface_mac(id, i));
        CHECK_FALSE(sw.interfaces[i].ipv4.has_value());
    }
    CHECK(doc.positions.at(id) == Position{50.0f, 60.0f});
    CHECK(validate(doc.network).empty());

    // The first free name, like hosts.
    const DeviceId sw2 = add_switch(doc, {});
    REQUIRE(remove_device(doc, id));
    CHECK(device(doc, sw2).name == "SW-2");
    CHECK(device(doc, add_switch(doc, {})).name == "SW-1");
}

TEST_CASE("hosts connect to a switch, each on the next free port", "[design][switch]") {
    Document doc;
    const DeviceId sw = add_switch(doc, {});
    const DeviceId pc1 = add_host(doc, {});
    const DeviceId pc2 = add_host(doc, {});

    REQUIRE(connect(doc, pc1, sw));
    REQUIRE(connect(doc, sw, pc2));

    CHECK(link_at(doc, sw, 0) != nullptr);
    CHECK(link_at(doc, sw, 1) != nullptr);
    CHECK(link_at(doc, sw, 2) == nullptr);
    CHECK(validate(doc.network).empty());
}

TEST_CASE("set_interface_count adds and removes ports at the end", "[design][switch]") {
    Document doc;
    const DeviceId sw = add_switch(doc, {});
    const DeviceId pc = add_host(doc, {});
    REQUIRE(connect(doc, LinkEndpoint{pc, 0}, LinkEndpoint{sw, 2}));

    SECTION("valid") {
        REQUIRE(set_interface_count(doc, sw, 24));
        const DeviceConfig& more = device(doc, sw);
        REQUIRE(more.interfaces.size() == 24);
        CHECK(more.interfaces[23].name == "port24");
        CHECK(more.interfaces[23].mac == interface_mac(sw, 23));

        REQUIRE(set_interface_count(doc, sw, SwitchMinPortCount + 1)); // port1..port3
        const DeviceConfig& fewer = device(doc, sw);
        REQUIRE(fewer.interfaces.size() == 3);
        CHECK(fewer.interfaces[2].name == "port3");
        // The cable on port3 is still there.
        CHECK(link_at(doc, sw, 2) != nullptr);

        REQUIRE(set_interface_count(doc, sw, SwitchMaxPortCount));
        CHECK(validate(doc.network).empty());
    }
    SECTION("a port with a cable is not removed; nothing changes") {
        const Document before = doc;
        const Result<void> result = set_interface_count(doc, sw, 2);
        REQUIRE_FALSE(result);
        CHECK(result.error().message == "cannot give \"SW-1\" 2 ports: port3 has a cable: remove "
                                        "the cable first, or choose a larger count");
        CHECK(doc == before);
    }
    SECTION("invalid counts and hosts: nothing changes") {
        const Document before = doc;
        const Result<void> few = set_interface_count(doc, sw, SwitchMinPortCount - 1);
        REQUIRE_FALSE(few);
        CHECK(few.error().message == "cannot give \"SW-1\" 1 port: a switch has from 2 to 48 "
                                     "ports; type a number in that range");
        CHECK_FALSE(set_interface_count(doc, sw, SwitchMaxPortCount + 1));
        const Result<void> host = set_interface_count(doc, pc, 4);
        REQUIRE_FALSE(host);
        CHECK(host.error().message ==
              "cannot change the interfaces of \"PC-1\": a host has exactly one interface");
        CHECK(doc == before);
    }
    SECTION("a device that does not exist") {
        const Document before = doc;
        const Result<void> missing = set_interface_count(doc, DeviceId{9}, 4);
        REQUIRE_FALSE(missing);
        CHECK(missing.error().message ==
              "cannot change the interfaces of device 9: it does not exist");
        CHECK(doc == before);
    }
}

TEST_CASE("connect can name both interfaces", "[design][switch]") {
    Document doc;
    const DeviceId sw = add_switch(doc, {});
    const DeviceId pc1 = add_host(doc, {});
    const DeviceId pc2 = add_host(doc, {});

    SECTION("valid") {
        const Result<LinkId> link = connect(doc, LinkEndpoint{pc1, 0}, LinkEndpoint{sw, 6});
        REQUIRE(link);
        const LinkConfig* made = find_link(doc, link.value());
        REQUIRE(made != nullptr);
        CHECK(made->a == LinkEndpoint{pc1, 0});
        CHECK(made->b == LinkEndpoint{sw, 6});
        CHECK(made->speed == DefaultLinkSpeed);
        // The automatic form still takes the first free port.
        REQUIRE(connect(doc, pc2, sw));
        CHECK(link_at(doc, sw, 0) != nullptr);
    }
    SECTION("invalid: nothing changes") {
        REQUIRE(connect(doc, LinkEndpoint{pc1, 0}, LinkEndpoint{sw, 2}));
        const Document before = doc;

        const Result<LinkId> taken = connect(doc, LinkEndpoint{pc2, 0}, LinkEndpoint{sw, 2});
        REQUIRE_FALSE(taken);
        CHECK(taken.error().message == "cannot connect: port3 of \"SW-1\" already has a cable");

        const Result<LinkId> no_port = connect(doc, LinkEndpoint{pc2, 0}, LinkEndpoint{sw, 8});
        REQUIRE_FALSE(no_port);
        CHECK(no_port.error().message == "cannot connect: \"SW-1\" has no interface 8");

        const Result<LinkId> host_busy = connect(doc, LinkEndpoint{pc1, 0}, LinkEndpoint{sw, 4});
        REQUIRE_FALSE(host_busy);
        CHECK(host_busy.error().message == "cannot connect: eth0 of \"PC-1\" already has a cable");

        const Result<LinkId> itself = connect(doc, LinkEndpoint{sw, 0}, LinkEndpoint{sw, 1});
        REQUIRE_FALSE(itself);
        CHECK(itself.error().message ==
              "cannot connect \"SW-1\" to itself; click a different device for the other end");
        CHECK(doc == before);
    }
    SECTION("a device that does not exist") {
        const Document before = doc;
        const Result<LinkId> missing =
            connect(doc, LinkEndpoint{pc1, 0}, LinkEndpoint{DeviceId{9}, 0});
        REQUIRE_FALSE(missing);
        CHECK(missing.error().message == "cannot connect device 9: it does not exist");
        CHECK(doc == before);
    }
}

TEST_CASE("a switch has no address and no gateway", "[design][switch]") {
    Document doc;
    const DeviceId sw = add_switch(doc, {});
    const Document before = doc;

    const netsim::Ipv4Prefix address{netsim::make_ipv4_address(192, 0, 2, 1), 24};
    const Result<void> ipv4 = netsim::design::set_interface_ipv4(doc, sw, 0, address);
    REQUIRE_FALSE(ipv4);
    CHECK(ipv4.error().message ==
          "cannot set the address of \"SW-1\": a switch has no IPv4 address");

    const Result<void> gateway =
        netsim::design::set_default_gateway(doc, sw, netsim::make_ipv4_address(192, 0, 2, 254));
    REQUIRE_FALSE(gateway);
    CHECK(gateway.error().message ==
          "cannot set the gateway of \"SW-1\": a switch has no default gateway");
    CHECK(doc == before);
}

// --- Routers -------------------------------------------------------------------

TEST_CASE("a new router has a name, two interfaces and no settings", "[design][router]") {
    Document doc;
    const DeviceId id = add_router(doc, {10.0f, 20.0f});
    const netsim::DeviceConfig* router = find_device(doc, id);
    REQUIRE(router != nullptr);
    CHECK(router->kind == netsim::DeviceKind::Router);
    CHECK(router->name == "R-1");
    REQUIRE(router->interfaces.size() == 2);
    CHECK(router->interfaces[0].name == "eth0");
    CHECK(router->interfaces[1].name == "eth1");
    CHECK(router->interfaces[1].mac == netsim::design::interface_mac(id, 1));
    CHECK_FALSE(router->interfaces[0].ipv4.has_value());
    CHECK(router->routes.empty());
    CHECK(doc.positions.at(id) == netsim::design::Position{10.0f, 20.0f});
    CHECK(find_device(doc, add_router(doc, {0.0f, 0.0f}))->name == "R-2");
}

TEST_CASE("a router's interface count can be changed within 2 to 16", "[design][router]") {
    Document doc;
    const DeviceId router = add_router(doc, {0.0f, 0.0f});

    REQUIRE(set_interface_count(doc, router, netsim::design::RouterMaxInterfaceCount));
    REQUIRE(find_device(doc, router)->interfaces.size() == 16);
    CHECK(find_device(doc, router)->interfaces[15].name == "eth15");
    REQUIRE(set_interface_count(doc, router, netsim::design::RouterMinInterfaceCount));
    CHECK(find_device(doc, router)->interfaces.size() == 2);

    const Document before = doc;
    const Result<void> few = set_interface_count(doc, router, 1);
    REQUIRE_FALSE(few);
    CHECK(few.error().message == "cannot give \"R-1\" 1 interface: a router has from 2 to 16 "
                                 "interfaces; type a number in that range");
    CHECK_FALSE(set_interface_count(doc, router, 17));
    CHECK(doc == before);
}

TEST_CASE("a router's interface with a cable is not removed", "[design][router]") {
    Document doc;
    const DeviceId router = add_router(doc, {0.0f, 0.0f});
    const DeviceId pc = add_host(doc, {100.0f, 0.0f});
    REQUIRE(set_interface_count(doc, router, 3));
    REQUIRE(connect(doc, LinkEndpoint{router, 2}, LinkEndpoint{pc, 0}));

    const Document before = doc;
    const Result<void> result = set_interface_count(doc, router, 2);
    REQUIRE_FALSE(result);
    CHECK(result.error().message == "cannot give \"R-1\" 2 interfaces: eth2 has a cable: remove "
                                    "the cable first, or choose a larger count");
    CHECK(doc == before);
}

TEST_CASE("a router has addresses but no default gateway", "[design][router]") {
    Document doc;
    const DeviceId router = add_router(doc, {0.0f, 0.0f});
    const netsim::Ipv4Prefix address{netsim::make_ipv4_address(192, 0, 2, 1), 24};
    CHECK(netsim::design::set_interface_ipv4(doc, router, 1, address));
    CHECK_FALSE(netsim::design::set_default_gateway(doc, router, address.address));
    CHECK_FALSE(find_device(doc, router)->default_gateway.has_value());
}

TEST_CASE("routes can be added, changed and removed", "[design][router]") {
    Document doc;
    const DeviceId router = add_router(doc, {0.0f, 0.0f});
    const auto routes = [&] { return find_device(doc, router)->routes; };

    REQUIRE(add_route(doc, router, "198.51.100.0/24", "192.0.2.254"));
    REQUIRE(add_route(doc, router, "0.0.0.0/0", "192.0.2.253"));
    REQUIRE(routes().size() == 2); // in the order entered
    CHECK(netsim::to_string(routes()[0].destination) == "198.51.100.0/24");
    CHECK(netsim::to_string(routes()[1].next_hop) == "192.0.2.253");

    REQUIRE(set_route(doc, router, 0, "203.0.113.0/24", "192.0.2.252"));
    CHECK(netsim::to_string(routes()[0].destination) == "203.0.113.0/24");
    CHECK(netsim::to_string(routes()[0].next_hop) == "192.0.2.252");

    REQUIRE(remove_route(doc, router, 0));
    REQUIRE(routes().size() == 1);
    CHECK(netsim::to_string(routes()[0].destination) == "0.0.0.0/0");

    // Readable but wrong for the network: kept, and reported by validate().
    CHECK(add_route(doc, router, "192.0.2.1/24", "192.0.2.254"));
}

TEST_CASE("route text that cannot be read gives the parser's message", "[design][router]") {
    Document doc;
    const DeviceId router = add_router(doc, {0.0f, 0.0f});
    REQUIRE(add_route(doc, router, "198.51.100.0/24", "192.0.2.254"));
    const Document before = doc;

    const Result<void> prefix = add_route(doc, router, "198.51.100.0", "192.0.2.254");
    REQUIRE_FALSE(prefix);
    CHECK(prefix.error().message == netsim::parse_ipv4_prefix("198.51.100.0").error().message);
    const Result<void> address = set_route(doc, router, 0, "198.51.100.0/24", "192.0.2.300");
    REQUIRE_FALSE(address);
    CHECK(address.error().message == netsim::parse_ipv4_address("192.0.2.300").error().message);
    CHECK(doc == before);
}

TEST_CASE("routes need a router and an existing route", "[design][router]") {
    Document doc;
    const DeviceId pc = add_host(doc, {0.0f, 0.0f});
    const DeviceId router = add_router(doc, {100.0f, 0.0f});
    const Document before = doc;

    CHECK_FALSE(add_route(doc, pc, "0.0.0.0/0", "192.0.2.1"));
    CHECK_FALSE(add_route(doc, DeviceId{9}, "0.0.0.0/0", "192.0.2.1"));
    CHECK_FALSE(set_route(doc, router, 0, "0.0.0.0/0", "192.0.2.1"));
    const Result<void> missing = remove_route(doc, router, 0);
    REQUIRE_FALSE(missing);
    CHECK(missing.error().message == "\"R-1\" has no route 0");
    CHECK(doc == before);
}
