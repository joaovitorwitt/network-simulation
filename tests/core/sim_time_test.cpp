#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("times are shown as seconds with nine decimals", "[sim_time]") {
    CHECK(netsim::format_seconds(0) == "0.000000000");
    CHECK(netsim::format_seconds(1234) == "0.000001234");
    CHECK(netsim::format_seconds((3 * netsim::Second) + 5) == "3.000000005");
    CHECK(netsim::format_seconds(12 * netsim::Second) == "12.000000000");
}
