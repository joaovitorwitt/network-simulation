#include <netsim/mac_address.hpp>

#include <catch2/catch_test_macros.hpp>

#include <map>

using netsim::BroadcastMac;
using netsim::is_broadcast;
using netsim::is_multicast;
using netsim::MacAddress;

namespace {

// RFC 9542 reserves 00-00-5E-00-53-00 to -FF for documentation.
constexpr MacAddress DocMac1{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x01}};
constexpr MacAddress DocMac2{{0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}};
// 01:00:5e:... is where IPv4 multicast groups are mapped (RFC 1112).
constexpr MacAddress Ipv4MulticastMac{{0x01, 0x00, 0x5E, 0x00, 0x00, 0x01}};

} // namespace

TEST_CASE("MAC addresses compare byte by byte", "[mac]") {
    REQUIRE(DocMac1 == DocMac1);
    REQUIRE(DocMac1 != DocMac2);
    REQUIRE(DocMac1 < DocMac2);
    REQUIRE(DocMac2 < BroadcastMac);
    // The first byte decides before the last one does.
    REQUIRE(MacAddress{{0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}} <
            MacAddress{{0x01, 0x00, 0x00, 0x00, 0x00, 0x00}});
    // A default-constructed address is 00:00:00:00:00:00.
    REQUIRE(MacAddress{} == MacAddress{{0, 0, 0, 0, 0, 0}});
}

TEST_CASE("MAC addresses can be map keys", "[mac]") {
    std::map<MacAddress, int> ports;
    ports[DocMac2] = 2;
    ports[DocMac1] = 1;

    REQUIRE(ports.begin()->first == DocMac1); // ordered, not insertion order
    REQUIRE(ports.at(DocMac2) == 2);
}

TEST_CASE("only ff:ff:ff:ff:ff:ff is broadcast", "[mac]") {
    REQUIRE(is_broadcast(BroadcastMac));
    REQUIRE_FALSE(is_broadcast(DocMac1));
    REQUIRE_FALSE(is_broadcast(Ipv4MulticastMac));
    REQUIRE_FALSE(is_broadcast(MacAddress{{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE}}));
}

TEST_CASE("the lowest bit of the first byte marks multicast", "[mac]") {
    REQUIRE(is_multicast(Ipv4MulticastMac));
    REQUIRE(is_multicast(BroadcastMac)); // broadcast is also multicast
    REQUIRE_FALSE(is_multicast(DocMac1));
    // 0x02 is the locally administered bit, not the multicast bit.
    REQUIRE_FALSE(is_multicast(MacAddress{{0x02, 0x00, 0x00, 0x00, 0x00, 0x01}}));
}

// Everything above works at compile time too.
static_assert(is_broadcast(BroadcastMac));
static_assert(!is_multicast(DocMac1));
static_assert(DocMac1 < DocMac2);
