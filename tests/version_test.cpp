#include <netsim/version.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

TEST_CASE("version numbers are non-negative", "[version]") {
    const netsim::Version v = netsim::version();

    CHECK(v.major >= 0);
    CHECK(v.minor >= 0);
    CHECK(v.patch >= 0);
}

TEST_CASE("version string matches the version numbers", "[version]") {
    const netsim::Version v = netsim::version();
    const std::string expected =
        std::to_string(v.major) + '.' + std::to_string(v.minor) + '.' + std::to_string(v.patch);

    REQUIRE(netsim::version_string() == expected);
}
