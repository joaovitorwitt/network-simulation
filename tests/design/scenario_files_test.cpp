// The design files of the scenario (tests/data/designs/): each is exactly the
// document scenario_test.cpp runs, saved and opened again.

#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <ios>
#include <iterator>
#include <string>

#include "scenario_designs.hpp"

namespace {

// Empty when the file cannot be read; the comparisons below then fail.
std::string read_design(const std::string& name) {
    std::ifstream file{std::string{NETSIM_TEST_DATA_DIR} + "/designs/" + name, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

void check_file(const std::string& name, const netsim::design::Document& expected) {
    INFO(name);
    const std::string text = read_design(name);
    const netsim::Result<netsim::design::Document> opened =
        netsim::design::document_from_json(text, name);
    REQUIRE(opened);
    CHECK(opened.value() == expected);
    // Saving what was opened gives the file again.
    const netsim::Result<std::string> saved = netsim::design::document_to_json(opened.value());
    REQUIRE(saved);
    CHECK(saved.value() == text);
}

} // namespace

TEST_CASE("the scenario's design files open as the scenario's networks", "[design][scenario]") {
    check_file("two-subnets-forgotten-gateway.json", netsim::test::forgotten_gateway());
    check_file("routing-loop.json", netsim::test::routing_loop());
}
