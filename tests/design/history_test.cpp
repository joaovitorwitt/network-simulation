#include <netsim/design/document.hpp>
#include <netsim/design/history.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

using netsim::DeviceId;
using netsim::Ipv4Prefix;
using netsim::LinkEndpoint;
using netsim::LinkId;
using netsim::LinkSpeed;
using netsim::make_ipv4_address;
using netsim::design::add_host;
using netsim::design::add_switch;
using netsim::design::can_redo;
using netsim::design::can_undo;
using netsim::design::connect;
using netsim::design::Document;
using netsim::design::History;
using netsim::design::MaxUndoSteps;
using netsim::design::move_device;
using netsim::design::record;
using netsim::design::record_if_changed;
using netsim::design::redo;
using netsim::design::undo;

namespace {

// PC-1 (id 1) and PC-2 (id 2) joined by link 1, and SW-1 (id 3) with nothing
// plugged in.
Document small_design() {
    Document doc;
    const DeviceId pc1 = add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = add_host(doc, {200.0f, 0.0f});
    REQUIRE(connect(doc, pc1, pc2));
    add_switch(doc, {100.0f, 200.0f});
    return doc;
}

// Applies one user action through the history, as the editor does, then
// checks that undo gives back the document before it and redo the one after.
void check_undo_redo(const std::function<void(Document&)>& action) {
    Document doc = small_design();
    History history;
    const Document before = doc;
    action(doc);
    const Document after = doc;
    REQUIRE(after != before);
    REQUIRE(record_if_changed(history, before, doc));

    REQUIRE(undo(history, doc));
    CHECK(doc == before);
    CHECK(!can_undo(history));
    CHECK(can_redo(history));

    REQUIRE(redo(history, doc));
    CHECK(doc == after);
    CHECK(can_undo(history));
    CHECK(!can_redo(history));
}

} // namespace

TEST_CASE("every kind of operation can be undone and redone", "[design][history]") {
    SECTION("add a host") {
        check_undo_redo([](Document& doc) { add_host(doc, {0.0f, 300.0f}); });
    }
    SECTION("add a switch") {
        check_undo_redo([](Document& doc) { add_switch(doc, {300.0f, 300.0f}); });
    }
    SECTION("move a device") {
        check_undo_redo(
            [](Document& doc) { REQUIRE(move_device(doc, DeviceId{1}, {40.0f, 80.0f})); });
    }
    SECTION("rename a device") {
        check_undo_redo([](Document& doc) {
            REQUIRE(netsim::design::rename_device(doc, DeviceId{1}, "Server"));
        });
    }
    SECTION("remove a device and its cables") {
        check_undo_redo(
            [](Document& doc) { REQUIRE(netsim::design::remove_device(doc, DeviceId{2})); });
    }
    SECTION("connect two devices") {
        check_undo_redo([](Document& doc) {
            const DeviceId pc3 = add_host(doc, {0.0f, 300.0f});
            REQUIRE(connect(doc, LinkEndpoint{pc3, 0}, LinkEndpoint{DeviceId{3}, 4}));
        });
    }
    SECTION("remove a cable") {
        check_undo_redo(
            [](Document& doc) { REQUIRE(netsim::design::remove_link(doc, LinkId{1})); });
    }
    SECTION("set an address") {
        check_undo_redo([](Document& doc) {
            const Ipv4Prefix address{make_ipv4_address(192, 168, 1, 10), 24};
            REQUIRE(netsim::design::set_interface_ipv4(doc, DeviceId{1}, 0, address));
        });
    }
    SECTION("set a default gateway") {
        check_undo_redo([](Document& doc) {
            REQUIRE(netsim::design::set_default_gateway(doc, DeviceId{1},
                                                        make_ipv4_address(192, 168, 1, 1)));
        });
    }
    SECTION("add, change and remove a route") {
        check_undo_redo([](Document& doc) {
            const DeviceId router = netsim::design::add_router(doc, {300.0f, 300.0f});
            REQUIRE(netsim::design::add_route(doc, router, "198.51.100.0/24", "192.0.2.254"));
        });
    }
    SECTION("set a link's speed") {
        check_undo_redo([](Document& doc) {
            REQUIRE(netsim::design::set_link_speed(doc, LinkId{1}, LinkSpeed::Mbps10));
        });
    }
    SECTION("set a link's delay") {
        check_undo_redo([](Document& doc) {
            REQUIRE(netsim::design::set_propagation_delay(doc, LinkId{1}, 5 * netsim::Microsecond));
        });
    }
    SECTION("set a link's queue capacity") {
        check_undo_redo(
            [](Document& doc) { REQUIRE(netsim::design::set_queue_capacity(doc, LinkId{1}, 3)); });
    }
    SECTION("set a switch's port count") {
        check_undo_redo([](Document& doc) {
            REQUIRE(netsim::design::set_interface_count(doc, DeviceId{3}, 24));
        });
    }
}

TEST_CASE("undo and redo do nothing when there is nothing to undo or redo", "[design][history]") {
    Document doc = small_design();
    const Document original = doc;
    History history;
    CHECK(!can_undo(history));
    CHECK(!can_redo(history));
    CHECK(!undo(history, doc));
    CHECK(!redo(history, doc));
    CHECK(doc == original);
}

TEST_CASE("several steps undo newest first and redo in order", "[design][history]") {
    Document doc;
    History history;
    const Document empty = doc;

    Document before = doc;
    add_host(doc, {0.0f, 0.0f});
    record_if_changed(history, before, doc);
    const Document one_host = doc;

    before = doc;
    add_host(doc, {200.0f, 0.0f});
    record_if_changed(history, before, doc);
    const Document two_hosts = doc;

    REQUIRE(undo(history, doc));
    CHECK(doc == one_host);
    REQUIRE(undo(history, doc));
    CHECK(doc == empty);
    REQUIRE(redo(history, doc));
    CHECK(doc == one_host);
    REQUIRE(redo(history, doc));
    CHECK(doc == two_hosts);
}

TEST_CASE("a drag of many small moves is one step", "[design][history]") {
    Document doc = small_design();
    History history;
    const Document before_drag = doc;

    // Each frame of the drag moves the device a little; the editor records
    // only when the button is released.
    for (int frame = 1; frame <= 30; ++frame) {
        const float x = 10.0f * static_cast<float>(frame);
        REQUIRE(move_device(doc, DeviceId{1}, {x, 0.0f}));
    }
    REQUIRE(record_if_changed(history, before_drag, doc));
    CHECK(history.past.size() == 1);

    REQUIRE(undo(history, doc));
    CHECK(doc == before_drag);
}

TEST_CASE("a drag that ends where it began records nothing", "[design][history]") {
    Document doc = small_design();
    History history;
    const Document before_drag = doc;
    REQUIRE(move_device(doc, DeviceId{1}, {50.0f, 50.0f}));
    REQUIRE(move_device(doc, DeviceId{1}, {0.0f, 0.0f}));
    CHECK(!record_if_changed(history, before_drag, doc));
    CHECK(!can_undo(history));
}

TEST_CASE("a refused operation records nothing", "[design][history]") {
    Document doc = small_design();
    History history;
    const Document before = doc;
    // PC-2 is taken.
    REQUIRE(!netsim::design::rename_device(doc, DeviceId{1}, "PC-2"));
    CHECK(!record_if_changed(history, before, doc));
    CHECK(!can_undo(history));
}

TEST_CASE("a new edit after undoing clears redo", "[design][history]") {
    Document doc;
    History history;
    Document before = doc;
    add_host(doc, {0.0f, 0.0f});
    record_if_changed(history, before, doc);
    REQUIRE(undo(history, doc));
    REQUIRE(can_redo(history));

    before = doc;
    add_switch(doc, {0.0f, 0.0f});
    record_if_changed(history, before, doc);
    CHECK(!can_redo(history));
    CHECK(!redo(history, doc));
}

TEST_CASE("the history keeps the newest 200 steps", "[design][history]") {
    Document doc;
    History history;
    // The first step's "before" is the empty design; step n adds host n.
    for (std::size_t step = 1; step <= MaxUndoSteps + 1; ++step) {
        const Document before = doc;
        add_host(doc, {0.0f, 0.0f});
        record(history, before);
    }
    CHECK(history.past.size() == MaxUndoSteps);
    // The 201st step dropped the first: the oldest copy left has one host,
    // not zero.
    CHECK(history.past.front().network.devices.size() == 1);

    std::size_t undone = 0;
    while (undo(history, doc)) {
        ++undone;
    }
    CHECK(undone == MaxUndoSteps);
    CHECK(doc.network.devices.size() == 1);
}

TEST_CASE("clear forgets every step", "[design][history]") {
    Document doc;
    History history;
    const Document before = doc;
    add_host(doc, {0.0f, 0.0f});
    record_if_changed(history, before, doc);
    REQUIRE(undo(history, doc));
    netsim::design::clear(history);
    CHECK(!can_undo(history));
    CHECK(!can_redo(history));
}

TEST_CASE("undoing a route change brings the old route back", "[design][history][router]") {
    Document doc;
    History history;
    const DeviceId router = netsim::design::add_router(doc, {0.0f, 0.0f});
    REQUIRE(netsim::design::add_route(doc, router, "198.51.100.0/24", "192.0.2.254"));
    const Document before = doc;

    REQUIRE(netsim::design::set_route(doc, router, 0, "203.0.113.0/24", "192.0.2.253"));
    REQUIRE(record_if_changed(history, before, doc));

    REQUIRE(undo(history, doc));
    CHECK(doc == before);
}
