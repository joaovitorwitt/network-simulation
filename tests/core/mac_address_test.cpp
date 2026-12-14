#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <map>
#include <string>
#include <string_view>

using netsim::BroadcastMac;
using netsim::is_broadcast;
using netsim::is_multicast;
using netsim::MacAddress;
using netsim::parse_mac_address;
using netsim::to_string;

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

// --- Text form (issue #10) ----------------------------------------------------

namespace {

// Parses text that must be rejected and returns the error message, so a test
// can check that the message says what is wrong. Returns "(accepted)" if the
// text parsed, which no expected message contains, so the check then fails.
std::string parse_error(std::string_view text) {
    const netsim::Result<MacAddress> result = parse_mac_address(text);
    if (result.has_value()) {
        return "(accepted)";
    }
    return result.error().message;
}

bool contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("MAC addresses print as lowercase pairs separated by colons", "[mac][text]") {
    REQUIRE(to_string(DocMac1) == "00:00:5e:00:53:01");
    REQUIRE(to_string(BroadcastMac) == "ff:ff:ff:ff:ff:ff");
    REQUIRE(to_string(MacAddress{}) == "00:00:00:00:00:00");
    REQUIRE(to_string(MacAddress{{0x12, 0x34, 0xAB, 0xCD, 0xEF, 0x09}}) == "12:34:ab:cd:ef:09");
}

TEST_CASE("MAC addresses parse with colons or hyphens, in either case", "[mac][text]") {
    const std::array<std::string_view, 4> spellings = {
        "00:00:5e:00:53:01",
        "00:00:5E:00:53:01",
        "00-00-5E-00-53-01",
        "00-00-5e-00-53-01",
    };
    for (const std::string_view text : spellings) {
        INFO("text: " << text);
        const netsim::Result<MacAddress> result = parse_mac_address(text);
        REQUIRE(result.has_value());
        REQUIRE(result.value() == DocMac1);
    }

    const netsim::Result<MacAddress> broadcast = parse_mac_address("FF:ff:Ff:fF:ff:ff");
    REQUIRE(broadcast.has_value());
    REQUIRE(broadcast.value() == BroadcastMac);
}

TEST_CASE("printing then parsing gives back the same MAC address", "[mac][text]") {
    const std::array<MacAddress, 6> addresses = {
        MacAddress{},     DocMac1,      DocMac2,
        Ipv4MulticastMac, BroadcastMac, MacAddress{{0x02, 0x00, 0x00, 0x00, 0x01, 0x00}},
    };
    for (const MacAddress& address : addresses) {
        const netsim::Result<MacAddress> result = parse_mac_address(to_string(address));
        REQUIRE(result.has_value());
        REQUIRE(result.value() == address);
    }
}

TEST_CASE("malformed MAC addresses are errors that say what is wrong", "[mac][text]") {
    REQUIRE(contains(parse_error(""), "empty"));
    REQUIRE(contains(parse_error("00:00:5e:00:53"), "5 pairs"));
    REQUIRE(contains(parse_error("00:00:5e:00:53:01:02"), "more than 6 pairs"));
    REQUIRE(contains(parse_error("0:0:5e:0:53:1"), "two hexadecimal digits"));
    REQUIRE(contains(parse_error("gg:00:00:00:00:00"), "two hexadecimal digits"));
    REQUIRE(contains(parse_error("00:00-5e:00:53:01"), "mixes"));
    REQUIRE(contains(parse_error("00:00:5e:00:53:01:"), "ends with a separator"));
    REQUIRE(contains(parse_error(" 00:00:5e:00:53:01"), "two hexadecimal digits"));
}

TEST_CASE("other near misses are rejected too", "[mac][text]") {
    // Each of these is wrong in a way the list above does not cover.
    const std::array<std::string_view, 10> texts = {
        "00:00:5e:00:53:01 ", // trailing space
        "00:00:5e:00:53:",    // a separator where the last pair should be
        "00.00.5e.00.53.01",  // dots are not a separator here
        "0000.5e00.5301",     // Cisco notation, out of scope
        "00005e005301",       // no separators at all
        "00::00:5e:00:53:01", // two separators in a row
        "+0:00:5e:00:53:01",  // a sign is not a hex digit
        "-0:00:5e:00:53:01",  // neither is a minus
        "0x:00:5e:00:53:01",  // nor a 0x prefix
        "000:00:5e:00:53:01", // three digits in a pair
    };
    for (const std::string_view text : texts) {
        INFO("text: \"" << text << '"');
        REQUIRE(!parse_mac_address(text).has_value());
    }
}
