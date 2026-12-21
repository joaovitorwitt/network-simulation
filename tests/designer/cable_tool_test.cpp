#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <vector>

#include "cable_tool.hpp"

using netsim::DeviceId;
using netsim::LinkConfig;
using netsim::LinkEndpoint;
using netsim::designer::CableDraft;
using netsim::designer::CableOutcome;
using netsim::designer::CableStep;
using netsim::designer::PortMenu;
namespace design = netsim::design;
namespace designer = netsim::designer;

namespace {

// The ends of the only link in the document, a first.
std::vector<LinkEndpoint> ends(const design::Document& doc) {
    if (doc.network.links.size() != 1) {
        return {};
    }
    const LinkConfig& link = doc.network.links.front();
    return {link.a, link.b};
}

} // namespace

TEST_CASE("two hosts: two clicks make the cable, no menu", "[designer][cable]") {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 0.0f});
    CableDraft draft;

    CHECK(designer::click_device(doc, draft, pc1).step == CableStep::Waiting);
    CHECK(draft.start == LinkEndpoint{pc1, 0});
    CHECK(!draft.menu.has_value());
    const CableOutcome made = designer::click_device(doc, draft, pc2);
    CHECK(made.step == CableStep::Connected);
    CHECK(made.link == doc.network.links.front().id);
    CHECK(ends(doc) == std::vector<LinkEndpoint>{{pc1, 0}, {pc2, 0}});
    CHECK(!designer::is_drafting(draft));
}

TEST_CASE("a host to a switch: the chosen port gets the cable", "[designer][cable]") {
    design::Document doc;
    const DeviceId pc = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId sw = design::add_switch(doc, {200.0f, 0.0f});
    CableDraft draft;

    REQUIRE(designer::click_device(doc, draft, pc).step == CableStep::Waiting);
    REQUIRE(designer::click_device(doc, draft, sw).step == CableStep::ChoosingPort);
    // Eight free ports, the first on top.
    const std::vector<std::uint32_t> all{0, 1, 2, 3, 4, 5, 6, 7};
    CHECK(draft.menu == PortMenu{.device = sw, .free = all});

    const CableOutcome made = designer::choose_port(doc, draft, 2);
    CHECK(made.step == CableStep::Connected);
    CHECK(ends(doc) == std::vector<LinkEndpoint>{{pc, 0}, {sw, 2}});
    CHECK(doc.network.devices.back().interfaces[2].name == "port3");
    CHECK(!designer::is_drafting(draft));
}

TEST_CASE("a cable can start on a chosen port of a switch", "[designer][cable]") {
    design::Document doc;
    const DeviceId sw = design::add_switch(doc, {0.0f, 0.0f});
    const DeviceId pc = design::add_host(doc, {200.0f, 0.0f});
    CableDraft draft;

    REQUIRE(designer::click_device(doc, draft, sw).step == CableStep::ChoosingPort);
    CHECK(designer::draft_device(draft) == sw);
    CHECK(designer::choose_port(doc, draft, 7).step == CableStep::Waiting);
    CHECK(draft.start == LinkEndpoint{sw, 7});
    CHECK(designer::click_device(doc, draft, pc).step == CableStep::Connected);
    CHECK(ends(doc) == std::vector<LinkEndpoint>{{sw, 7}, {pc, 0}});
}

TEST_CASE("the menu lists only the free ports", "[designer][cable]") {
    design::Document doc;
    const DeviceId sw = design::add_switch(doc, {0.0f, 0.0f});
    REQUIRE(design::set_interface_count(doc, sw, 3));
    const DeviceId pc1 = design::add_host(doc, {200.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 100.0f});
    REQUIRE(design::connect(doc, LinkEndpoint{pc1, 0}, LinkEndpoint{sw, 0}));
    CHECK(designer::free_interfaces(doc, sw) == std::vector<std::uint32_t>{1, 2});

    CableDraft draft;
    REQUIRE(designer::click_device(doc, draft, pc2).step == CableStep::Waiting);
    REQUIRE(designer::click_device(doc, draft, sw).step == CableStep::ChoosingPort);
    CHECK(draft.menu.value_or(PortMenu{}).free == std::vector<std::uint32_t>{1, 2});
    // A port that is not in the menu is refused, and the cable is gone.
    const CableOutcome refused = designer::choose_port(doc, draft, 0);
    CHECK(refused.step == CableStep::Failed);
    CHECK(!designer::is_drafting(draft));
    CHECK(doc.network.links.size() == 1);
}

TEST_CASE("one free port left: no menu", "[designer][cable]") {
    design::Document doc;
    const DeviceId sw = design::add_switch(doc, {0.0f, 0.0f});
    REQUIRE(design::set_interface_count(doc, sw, 2));
    const DeviceId pc1 = design::add_host(doc, {200.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 100.0f});
    REQUIRE(design::connect(doc, LinkEndpoint{pc1, 0}, LinkEndpoint{sw, 0}));

    CableDraft draft;
    REQUIRE(designer::click_device(doc, draft, pc2).step == CableStep::Waiting);
    CHECK(designer::click_device(doc, draft, sw).step == CableStep::Connected);
    CHECK(doc.network.links.back().b == LinkEndpoint{sw, 1});
}

TEST_CASE("a cable cannot use a full device or end where it started", "[designer][cable]") {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 0.0f});
    const DeviceId pc3 = design::add_host(doc, {400.0f, 0.0f});
    REQUIRE(design::connect(doc, pc1, pc2));
    CableDraft draft;

    const CableOutcome full = designer::click_device(doc, draft, pc1);
    CHECK(full.step == CableStep::Failed);
    CHECK(
        full.error ==
        "cannot connect \"PC-1\": its only interface already has a cable; remove the cable first");

    REQUIRE(designer::click_device(doc, draft, pc3).step == CableStep::Waiting);
    const CableOutcome itself = designer::click_device(doc, draft, pc3);
    CHECK(itself.step == CableStep::Failed);
    CHECK(itself.error == "cannot connect \"PC-3\" to itself; click a different device");
    CHECK(!designer::is_drafting(draft));
}

TEST_CASE("cancelling throws the half-made cable away", "[designer][cable]") {
    design::Document doc;
    const DeviceId pc = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId sw = design::add_switch(doc, {200.0f, 0.0f});
    CableDraft draft;
    REQUIRE(designer::click_device(doc, draft, pc).step == CableStep::Waiting);
    REQUIRE(designer::click_device(doc, draft, sw).step == CableStep::ChoosingPort);

    designer::cancel_cable(draft);
    CHECK(draft == CableDraft{});
    CHECK(designer::draft_device(draft) == std::nullopt);
    CHECK(designer::choose_port(doc, draft, 0).step == CableStep::Failed);
    CHECK(doc.network.links.empty());
}
