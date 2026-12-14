#include <netsim/ipv4_address.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using netsim::broadcast_address;
using netsim::contains;
using netsim::Ipv4Address;
using netsim::Ipv4Prefix;
using netsim::make_ipv4_address;
using netsim::mask;
using netsim::network_address;
using netsim::parse_ipv4_address;
using netsim::parse_ipv4_prefix;
using netsim::to_string;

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

// --- Text form (issue #20) ----------------------------------------------------

namespace {

// Parses text that must be rejected and returns the error message, so a test
// can check that the message says what is wrong. Returns "(accepted)" if the
// text parsed, which no expected message contains, so the check then fails.
std::string address_error(std::string_view text) {
    const netsim::Result<Ipv4Address> result = parse_ipv4_address(text);
    if (result.has_value()) {
        return "(accepted)";
    }
    return result.error().message;
}

std::string prefix_error(std::string_view text) {
    const netsim::Result<Ipv4Prefix> result = parse_ipv4_prefix(text);
    if (result.has_value()) {
        return "(accepted)";
    }
    return result.error().message;
}

bool has(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("addresses convert to text and back", "[ipv4][text]") {
    const std::array<Ipv4Address, 3> addresses = {
        make_ipv4_address(0, 0, 0, 0),
        make_ipv4_address(192, 0, 2, 1),
        make_ipv4_address(255, 255, 255, 255),
    };
    const std::array<std::string_view, 3> texts = {
        "0.0.0.0",
        "192.0.2.1",
        "255.255.255.255",
    };
    for (std::size_t i = 0; i < addresses.size(); ++i) {
        INFO("text: " << texts[i]);
        REQUIRE(to_string(addresses[i]) == texts[i]);
        const netsim::Result<Ipv4Address> parsed = parse_ipv4_address(texts[i]);
        REQUIRE(parsed.has_value());
        REQUIRE(parsed.value() == addresses[i]);
    }
}

TEST_CASE("malformed addresses are errors that say what is wrong", "[ipv4][text]") {
    REQUIRE(has(address_error(""), "empty"));
    REQUIRE(has(address_error("192.0.2"), "3 parts; expected 4"));
    REQUIRE(has(address_error("192.0.2.1.5"), "5 parts; expected 4"));
    REQUIRE(has(address_error("256.0.0.1"), "part 1 must be between 0 and 255, found 256"));
    REQUIRE(has(address_error("192.0.2.01"), "leading zero"));
    REQUIRE(has(address_error("192..2.1"), "part 2 is empty"));
    REQUIRE(has(address_error("192.0.2.1 "), "only the digits"));
    REQUIRE(has(address_error("-1.0.0.0"), "only the digits"));
    // Every message names the text it is about.
    REQUIRE(has(address_error("256.0.0.1"), "\"256.0.0.1\""));
}

TEST_CASE("other near-miss addresses are rejected too", "[ipv4][text]") {
    // Each of these is wrong in a way the list above does not cover.
    const std::array<std::string_view, 9> texts = {
        " 192.0.2.1",        // leading space
        "+1.0.0.0",          // a plus sign
        "192.0.2.",          // ends with a dot
        ".192.0.2.1",        // starts with a dot
        "0x7f.0.0.1",        // hexadecimal
        "010.0.0.1",         // octal-looking
        "99999999999.0.0.1", // too large for unsigned
        "192.0.2.1/24",      // a prefix is not an address
        "3221225985",        // one 32-bit number, which inet_aton accepts
    };
    for (const std::string_view text : texts) {
        INFO("text: \"" << text << '"');
        REQUIRE(!parse_ipv4_address(text).has_value());
    }
}

TEST_CASE("prefixes convert to text and back, keeping the host bits", "[ipv4][text]") {
    const Ipv4Prefix prefix{make_ipv4_address(192, 168, 1, 10), 24};
    REQUIRE(to_string(prefix) == "192.168.1.10/24");

    const netsim::Result<Ipv4Prefix> parsed = parse_ipv4_prefix("192.168.1.10/24");
    REQUIRE(parsed.has_value());
    REQUIRE(parsed.value() == prefix); // not 192.168.1.0/24

    const netsim::Result<Ipv4Prefix> zero = parse_ipv4_prefix("0.0.0.0/0");
    REQUIRE(zero.has_value());
    REQUIRE(zero.value() == Ipv4Prefix{Ipv4Address{}, 0});

    const netsim::Result<Ipv4Prefix> host = parse_ipv4_prefix("203.0.113.9/32");
    REQUIRE(host.has_value());
    REQUIRE(host.value() == Ipv4Prefix{make_ipv4_address(203, 0, 113, 9), 32});
}

TEST_CASE("malformed prefixes are errors that say what is wrong", "[ipv4][text]") {
    REQUIRE(has(prefix_error("192.168.1.10/33"), "between 0 and 32, found 33"));
    REQUIRE(has(prefix_error("192.168.1.10/"), "prefix length is empty"));
    REQUIRE(has(prefix_error("192.168.1.10/-1"), "only the digits"));
    REQUIRE(has(prefix_error("192.168.1.10"), "needs '/'"));
    REQUIRE(has(prefix_error(""), "empty"));
    REQUIRE(has(prefix_error("/24"), "address is empty"));
    REQUIRE(has(prefix_error("256.0.0.1/8"), "found 256"));
    REQUIRE(has(prefix_error("192.168.1.10/024"), "leading zero"));
    REQUIRE(has(prefix_error("192.168.1.10/24/8"), "only the digits"));
    REQUIRE(has(prefix_error("192.168.1.10/24"), "(accepted)"));
}
