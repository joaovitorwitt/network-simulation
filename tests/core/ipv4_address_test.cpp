#include <netsim/ipv4_address.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>

using netsim::broadcast_address;
using netsim::contains;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::make_ipv4_address;
using netsim::mask;
using netsim::network_address;

// RFC 5737 reserves 192.0.2.0/24, 198.51.100.0/24 and 203.0.113.0/24 for
// documentation.

TEST_CASE("an address is a host-order number", "[ipv4]") {
    REQUIRE(make_ipv4_address(192, 0, 2, 1).value == 0xC0000201U);
    REQUIRE(make_ipv4_address(255, 255, 255, 255).value == 0xFFFFFFFFU);
    REQUIRE(make_ipv4_address(0, 0, 0, 0) == Ipv4Address{});
}

TEST_CASE("addresses compare as numbers", "[ipv4]") {
    REQUIRE(make_ipv4_address(10, 0, 0, 1) < make_ipv4_address(192, 0, 2, 1));
    REQUIRE(make_ipv4_address(192, 0, 2, 1) < make_ipv4_address(192, 0, 2, 2));
    REQUIRE(make_ipv4_address(192, 0, 2, 255) < make_ipv4_address(192, 0, 3, 0));
}

TEST_CASE("192.0.2.77/24: network, broadcast and membership", "[ipv4]") {
    const Ipv4Prefix prefix{make_ipv4_address(192, 0, 2, 77), 24};

    REQUIRE(mask(prefix) == make_ipv4_address(255, 255, 255, 0));
    REQUIRE(network_address(prefix) == make_ipv4_address(192, 0, 2, 0));
    REQUIRE(broadcast_address(prefix) == make_ipv4_address(192, 0, 2, 255));
    REQUIRE(contains(prefix, make_ipv4_address(192, 0, 2, 1)));
    REQUIRE(!contains(prefix, make_ipv4_address(192, 0, 3, 1)));
}

TEST_CASE("length 0 contains every address", "[ipv4]") {
    // The mask would be 0xFFFFFFFF << 32, which is undefined behavior: the
    // code answers length 0 without shifting.
    const Ipv4Prefix everything{make_ipv4_address(192, 0, 2, 77), 0};

    REQUIRE(mask(everything) == Ipv4Address{0});
    REQUIRE(network_address(everything) == Ipv4Address{0});
    REQUIRE(broadcast_address(everything) == make_ipv4_address(255, 255, 255, 255));
    REQUIRE(contains(everything, make_ipv4_address(10, 0, 0, 1)));
    REQUIRE(contains(everything, make_ipv4_address(255, 255, 255, 255)));
}

TEST_CASE("length 31 is a pair of addresses", "[ipv4]") {
    // RFC 3021: /31 for point-to-point links, two hosts and no broadcast.
    const Ipv4Prefix pair{make_ipv4_address(198, 51, 100, 7), 31};

    REQUIRE(mask(pair) == make_ipv4_address(255, 255, 255, 254));
    REQUIRE(network_address(pair) == make_ipv4_address(198, 51, 100, 6));
    REQUIRE(broadcast_address(pair) == make_ipv4_address(198, 51, 100, 7));
    REQUIRE(contains(pair, make_ipv4_address(198, 51, 100, 6)));
    REQUIRE(!contains(pair, make_ipv4_address(198, 51, 100, 8)));
}

TEST_CASE("length 32 is one address", "[ipv4]") {
    const Ipv4Prefix single{make_ipv4_address(203, 0, 113, 9), 32};

    REQUIRE(mask(single) == make_ipv4_address(255, 255, 255, 255));
    REQUIRE(network_address(single) == make_ipv4_address(203, 0, 113, 9));
    REQUIRE(broadcast_address(single) == make_ipv4_address(203, 0, 113, 9));
    REQUIRE(contains(single, make_ipv4_address(203, 0, 113, 9)));
    REQUIRE(!contains(single, make_ipv4_address(203, 0, 113, 8)));
}

TEST_CASE("every length gives a mask of that many leading ones", "[ipv4]") {
    for (std::uint8_t length = 0; length <= 32; ++length) {
        const std::uint32_t value = mask(Ipv4Prefix{Ipv4Address{}, length}).value;
        unsigned ones = 0;
        std::uint32_t rest = value;
        while ((rest & 0x80000000U) != 0) {
            ++ones;
            rest <<= 1U;
        }
        INFO("length " << unsigned{length});
        REQUIRE(ones == length);
        REQUIRE(rest == 0); // no one bit after the first zero
    }
}
