#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

#include "canvas_view.hpp"
#include "properties.hpp"

using netsim::DeviceId;
using netsim::LinkId;
using netsim::Result;
using netsim::designer::Field;
using netsim::designer::FieldKey;
using netsim::designer::Item;
using netsim::designer::PropertiesState;
namespace design = netsim::design;
namespace designer = netsim::designer;

namespace {

// PC-1 (device 1) and PC-2 (device 2), joined by link 1.
design::Document two_hosts() {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 0.0f});
    REQUIRE(design::connect(doc, pc1, pc2));
    return doc;
}

constexpr FieldKey Pc1Address{.item = designer::device_item(DeviceId{1}), .field = Field::Address};
constexpr FieldKey Pc2Address{.item = designer::device_item(DeviceId{2}), .field = Field::Address};

// The edit in progress. REQUIRE stops the test when there is none, but
// clang-tidy does not know that, so the branch makes the access visibly safe.
designer::FieldEdit& edit_of(PropertiesState& state) {
    REQUIRE(state.edit.has_value());
    if (!state.edit.has_value()) {
        state.edit.emplace();
    }
    return *state.edit;
}

std::optional<netsim::Ipv4Prefix> address_of(const design::Document& doc, DeviceId id) {
    const netsim::DeviceConfig* device = design::find_device(doc, id);
    REQUIRE(device != nullptr);
    return device->interfaces.front().ipv4;
}

} // namespace

TEST_CASE("a valid text reaches the document when committed", "[designer][properties]") {
    design::Document doc = two_hosts();
    PropertiesState state;

    designer::begin_edit(state, doc, Pc1Address);
    REQUIRE(state.edit.has_value());
    CHECK(edit_of(state).text.empty()); // no address yet
    edit_of(state).text = "192.168.1.10/24";
    // Typing alone changes nothing.
    CHECK_FALSE(address_of(doc, DeviceId{1}).has_value());

    REQUIRE(designer::commit_edit(state, doc));
    CHECK_FALSE(state.edit.has_value());
    const netsim::Ipv4Prefix expected{netsim::make_ipv4_address(192, 168, 1, 10), 24};
    CHECK(address_of(doc, DeviceId{1}) == expected);
    CHECK(designer::field_text(doc, Pc1Address) == "192.168.1.10/24");
}

TEST_CASE("an invalid text does not reach the document", "[designer][properties]") {
    design::Document doc = two_hosts();
    const design::Document before = doc;
    PropertiesState state;

    designer::begin_edit(state, doc, Pc1Address);
    edit_of(state).text = "192.168.1.300/24";
    const Result<void> committed = designer::commit_edit(state, doc);

    CHECK_FALSE(committed);
    CHECK(doc == before);
    // The field keeps the text and says why, with the parser's own message.
    REQUIRE(state.edit.has_value());
    CHECK(edit_of(state).text == "192.168.1.300/24");
    CHECK(edit_of(state).error.starts_with("invalid IPv4 prefix \"192.168.1.300/24\""));

    // Clicking the field again keeps the text, so the typo can be fixed.
    designer::begin_edit(state, doc, Pc1Address);
    CHECK(edit_of(state).text == "192.168.1.300/24");
    edit_of(state).text = "192.168.1.30/24";
    REQUIRE(designer::commit_edit(state, doc));
    CHECK_FALSE(state.edit.has_value());
}

TEST_CASE("changing the selection throws the edit away", "[designer][properties]") {
    design::Document doc = two_hosts();
    const design::Document before = doc;
    PropertiesState state;

    designer::begin_edit(state, doc, Pc1Address);
    edit_of(state).text = "192.168.1.10/24";

    designer::follow_selection(state, designer::device_item(DeviceId{1}));
    CHECK(state.edit.has_value()); // the same device: nothing to do

    designer::follow_selection(state, designer::device_item(DeviceId{2}));
    CHECK_FALSE(state.edit.has_value());
    // A commit now has nothing to apply: PC-2 is not given PC-1's text.
    REQUIRE(designer::commit_edit(state, doc));
    CHECK(doc == before);
    CHECK(designer::field_text(doc, Pc2Address).empty());
}

TEST_CASE("a field starts from the document's value; Escape drops the edit",
          "[designer][properties]") {
    design::Document doc = two_hosts();
    REQUIRE(design::set_interface_ipv4(
        doc, DeviceId{2}, 0, netsim::Ipv4Prefix{netsim::make_ipv4_address(10, 0, 0, 2), 8}));
    PropertiesState state;

    designer::begin_edit(state, doc, Pc2Address);
    CHECK(edit_of(state).text == "10.0.0.2/8");
    edit_of(state).text = "garbage";
    designer::cancel_edit(state);
    CHECK_FALSE(state.edit.has_value());
    CHECK(designer::field_text(doc, Pc2Address) == "10.0.0.2/8");
}

TEST_CASE("each field reads its own kind of text", "[designer][properties]") {
    design::Document doc = two_hosts();
    const designer::Item pc1 = designer::device_item(DeviceId{1});
    const designer::Item cable = designer::link_item(LinkId{1});

    SECTION("an empty address or gateway means none") {
        REQUIRE(designer::apply_field(doc, Pc1Address, "192.168.1.10/24"));
        REQUIRE(designer::apply_field(doc, {pc1, Field::Gateway}, " 192.168.1.1 "));
        CHECK(designer::field_text(doc, {pc1, Field::Gateway}) == "192.168.1.1");
        REQUIRE(designer::apply_field(doc, Pc1Address, ""));
        REQUIRE(designer::apply_field(doc, {pc1, Field::Gateway}, "  "));
        CHECK_FALSE(address_of(doc, DeviceId{1}).has_value());
        CHECK(designer::field_text(doc, {pc1, Field::Gateway}).empty());
    }
    SECTION("an address needs its prefix length") {
        const Result<void> applied = designer::apply_field(doc, Pc1Address, "192.168.1.10");
        REQUIRE_FALSE(applied);
        CHECK(applied.error().message.starts_with("invalid IPv4 prefix"));
    }
    SECTION("a name that another device has is refused") {
        const Result<void> applied = designer::apply_field(doc, {pc1, Field::Name}, "PC-2");
        REQUIRE_FALSE(applied);
        CHECK(applied.error().message.ends_with("choose a different one"));
        REQUIRE(designer::apply_field(doc, {pc1, Field::Name}, "Laptop"));
        CHECK(designer::field_text(doc, {pc1, Field::Name}) == "Laptop");
    }
    SECTION("a link's delay and queue") {
        REQUIRE(designer::apply_field(doc, {cable, Field::Delay}, "5 us"));
        CHECK(designer::field_text(doc, {cable, Field::Delay}) == "5 us");
        REQUIRE(designer::apply_field(doc, {cable, Field::QueueCapacity}, "0"));
        CHECK(designer::field_text(doc, {cable, Field::QueueCapacity}) == "0");
        CHECK_FALSE(designer::apply_field(doc, {cable, Field::QueueCapacity}, "-1"));
        CHECK_FALSE(designer::apply_field(doc, {cable, Field::QueueCapacity}, "4294967296"));
        CHECK_FALSE(designer::apply_field(doc, {cable, Field::Delay}, "2 s"));
    }
    SECTION("an item that is gone") {
        const FieldKey gone{.item = designer::device_item(DeviceId{9}), .field = Field::Address};
        CHECK_FALSE(designer::apply_field(doc, gone, "192.168.1.10/24"));
        CHECK(designer::field_text(doc, gone).empty());
    }
}

TEST_CASE("durations are typed with a unit and shown in the largest exact one",
          "[designer][properties]") {
    using netsim::Microsecond;
    using netsim::Millisecond;
    using netsim::Second;

    CHECK(designer::parse_duration("500").value() == 500);
    CHECK(designer::parse_duration("500 ns").value() == 500);
    CHECK(designer::parse_duration("5us").value() == 5 * Microsecond);
    CHECK(designer::parse_duration("2 ms").value() == 2 * Millisecond);
    CHECK(designer::parse_duration("1 s").value() == Second);
    CHECK_FALSE(designer::parse_duration(""));
    CHECK_FALSE(designer::parse_duration("ms"));
    CHECK_FALSE(designer::parse_duration("5 minutes"));
    CHECK_FALSE(designer::parse_duration("-5 us"));
    CHECK_FALSE(designer::parse_duration("1.5 us"));
    CHECK_FALSE(designer::parse_duration("99999999999999999999 s"));

    CHECK(designer::format_duration(0) == "0 ns");
    CHECK(designer::format_duration(500) == "500 ns");
    CHECK(designer::format_duration(1500) == "1500 ns");
    CHECK(designer::format_duration(5 * Microsecond) == "5 us");
    CHECK(designer::format_duration(Millisecond) == "1 ms");
    CHECK(designer::format_duration(2 * Second) == "2 s");
}

TEST_CASE("problems are computed again only when the network changes", "[designer][properties]") {
    design::Document doc = two_hosts();
    designer::ProblemList list;

    CHECK(designer::refresh_problems(list, doc.network));
    CHECK(list.problems.empty());
    // Every later frame with the same network: no new validation.
    CHECK_FALSE(designer::refresh_problems(list, doc.network));
    CHECK_FALSE(designer::refresh_problems(list, doc.network));
    CHECK(list.validations == 1);

    REQUIRE(designer::apply_field(doc, Pc1Address, "127.0.0.1/8"));
    CHECK(designer::refresh_problems(list, doc.network));
    CHECK(list.validations == 2);
    REQUIRE(list.problems.size() == 1);
    CHECK(designer::problem_item(list.problems.front()) == designer::device_item(DeviceId{1}));
    CHECK(designer::problems_of(list.problems, designer::device_item(DeviceId{1})).size() == 1);
    CHECK(designer::problems_of(list.problems, designer::device_item(DeviceId{2})).empty());

    // Moving a device changes the document, not the network: nothing to do.
    REQUIRE(design::move_device(doc, DeviceId{2}, {300.0f, 0.0f}));
    CHECK_FALSE(designer::refresh_problems(list, doc.network));
}

TEST_CASE("a switch's port count is typed as a number", "[designer][properties]") {
    design::Document doc = two_hosts();
    const DeviceId sw = design::add_switch(doc, {100.0f, 200.0f});
    const FieldKey ports{.item = designer::device_item(sw), .field = Field::PortCount};
    CHECK(designer::field_text(doc, ports) == "8");

    REQUIRE(designer::apply_field(doc, ports, " 24 "));
    CHECK(designer::field_text(doc, ports) == "24");

    // Not a number, or out of range: refused, with the reason.
    const Result<void> word = designer::apply_field(doc, ports, "many");
    REQUIRE(!word);
    CHECK(word.error().message ==
          "invalid port count \"many\": type a whole number of ports, such as 8");
    CHECK(!designer::apply_field(doc, ports, "49"));
    CHECK(!designer::apply_field(doc, ports, "1"));
    CHECK(designer::field_text(doc, ports) == "24");

    // A port with a cable cannot go: set_interface_count's message stays with the
    // field, and the switch keeps its ports.
    const DeviceId pc3 = design::add_host(doc, {300.0f, 200.0f});
    REQUIRE(design::connect(doc, netsim::LinkEndpoint{pc3, 0}, netsim::LinkEndpoint{sw, 23}));
    PropertiesState state;
    designer::begin_edit(state, doc, ports);
    edit_of(state).text = "8";
    CHECK(!designer::commit_edit(state, doc));
    CHECK(edit_of(state).error == "cannot give \"SW-1\" 8 ports: port24 has a cable: remove the "
                                  "cable first, or choose a larger count");
    CHECK(designer::field_text(doc, ports) == "24");
}

TEST_CASE("a router's interfaces get their addresses one by one", "[designer][properties]") {
    design::Document doc;
    const DeviceId router = design::add_router(doc, {0.0f, 0.0f});
    const Item item = designer::device_item(router);
    const FieldKey eth0{.item = item, .field = Field::Address, .index = 0};
    const FieldKey eth1{.item = item, .field = Field::Address, .index = 1};

    REQUIRE(designer::apply_field(doc, eth1, " 198.51.100.254/24 "));
    CHECK(designer::field_text(doc, eth0).empty());
    CHECK(designer::field_text(doc, eth1) == "198.51.100.254/24");
    CHECK(!designer::apply_field(doc, eth1, "198.51.100.254"));
    CHECK(designer::field_text(doc, eth1) == "198.51.100.254/24");
    REQUIRE(designer::apply_field(doc, eth1, ""));
    CHECK(designer::field_text(doc, eth1).empty());

    const FieldKey count{.item = item, .field = Field::PortCount};
    const Result<void> word = designer::apply_field(doc, count, "two");
    REQUIRE(!word);
    CHECK(word.error().message ==
          "invalid interface count \"two\": type a whole number of interfaces, such as 2");
    REQUIRE(designer::apply_field(doc, count, "3"));
    CHECK(designer::field_text(doc, count) == "3");
}

TEST_CASE("a new route is added once both its fields can be read", "[designer][properties]") {
    design::Document doc;
    const DeviceId router = design::add_router(doc, {0.0f, 0.0f});
    const Item item = designer::device_item(router);
    const FieldKey destination{.item = item, .field = Field::RouteDestination, .index = 0};
    const FieldKey next_hop{.item = item, .field = Field::RouteNextHop, .index = 0};
    PropertiesState state;
    designer::begin_route(state, router);

    // A bad value stays in its field, with the reason.
    designer::begin_edit(state, doc, destination);
    edit_of(state).text = "0.0.0.0";
    CHECK(!designer::commit_edit(state, doc));
    CHECK(!edit_of(state).error.empty());

    edit_of(state).text = "0.0.0.0/0";
    REQUIRE(designer::commit_edit(state, doc));
    // Only one half so far: nothing in the document, the row keeps the text.
    CHECK(design::find_device(doc, router)->routes.empty());
    CHECK(designer::shown_text(state, doc, destination) == "0.0.0.0/0");

    designer::begin_edit(state, doc, next_hop);
    edit_of(state).text = "192.0.2.254";
    REQUIRE(designer::commit_edit(state, doc));
    CHECK(!state.draft.has_value());
    CHECK(designer::field_text(doc, destination) == "0.0.0.0/0");
    CHECK(designer::field_text(doc, next_hop) == "192.0.2.254");

    // Changing one field of a route leaves the other as it is.
    REQUIRE(designer::apply_field(doc, next_hop, "192.0.2.1"));
    CHECK(designer::field_text(doc, destination) == "0.0.0.0/0");
    CHECK(designer::field_text(doc, next_hop) == "192.0.2.1");
    CHECK(!designer::apply_field(doc, next_hop, "nowhere"));
    CHECK(designer::field_text(doc, next_hop) == "192.0.2.1");
}

TEST_CASE("removing a route drops the text typed in the rows", "[designer][properties]") {
    design::Document doc;
    const DeviceId router = design::add_router(doc, {0.0f, 0.0f});
    REQUIRE(design::add_route(doc, router, "0.0.0.0/0", "192.0.2.1"));
    const FieldKey next_hop{
        .item = designer::device_item(router),
        .field = Field::RouteNextHop,
        .index = 0,
    };
    PropertiesState state;

    // The row being added goes without touching the document.
    designer::begin_route(state, router);
    REQUIRE(designer::remove_route_row(state, doc, router, 1));
    CHECK(!state.draft.has_value());
    CHECK(design::find_device(doc, router)->routes.size() == 1);

    designer::begin_edit(state, doc, next_hop);
    REQUIRE(designer::remove_route_row(state, doc, router, 0));
    CHECK(!state.edit.has_value());
    CHECK(design::find_device(doc, router)->routes.empty());
}

TEST_CASE("text typed over a value that changed meanwhile is dropped", "[designer][properties]") {
    design::Document doc = two_hosts();
    PropertiesState state;
    designer::begin_edit(state, doc, Pc1Address);
    edit_of(state).text = "192.168.1.1";
    designer::drop_stale_edit(state, doc);
    CHECK(state.edit.has_value());

    // As an undo would: the value under the field is another one now.
    REQUIRE(designer::apply_field(doc, Pc1Address, "10.0.0.1/8"));
    designer::drop_stale_edit(state, doc);
    CHECK(!state.edit.has_value());
}

TEST_CASE("moving to another field commits the one left behind", "[designer][properties]") {
    design::Document doc = two_hosts();
    const FieldKey name{.item = designer::device_item(DeviceId{1}), .field = Field::Name};
    PropertiesState state;
    designer::begin_edit(state, doc, Pc1Address);
    // The same field, or one whose text did not change: nothing to commit.
    REQUIRE(designer::commit_left_behind(state, doc, Pc1Address));
    REQUIRE(designer::commit_left_behind(state, doc, name));
    CHECK(state.edit.has_value());

    edit_of(state).text = "10.0.0.1/8";
    REQUIRE(designer::commit_left_behind(state, doc, name));
    CHECK(designer::field_text(doc, Pc1Address) == "10.0.0.1/8");
    CHECK(!state.edit.has_value());
}
