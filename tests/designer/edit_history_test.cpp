#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <catch2/catch_test_macros.hpp>

#include <optional>

#include "canvas_view.hpp"
#include "document_file.hpp"
#include "edit_history.hpp"

using netsim::DeviceId;
using netsim::LinkId;
using netsim::design::add_host;
using netsim::design::connect;
using netsim::design::Document;
using netsim::design::move_device;
using netsim::design::Position;
using netsim::designer::can_redo_edit;
using netsim::designer::can_undo_edit;
using netsim::designer::device_item;
using netsim::designer::DocumentFile;
using netsim::designer::EditHistory;
using netsim::designer::existing_item;
using netsim::designer::has_unsaved_changes;
using netsim::designer::Item;
using netsim::designer::link_item;
using netsim::designer::mark_saved;
using netsim::designer::record_edits;
using netsim::designer::redo_edit;
using netsim::designer::reset_history;
using netsim::designer::undo_edit;

namespace {

// PC-1 (id 1) and PC-2 (id 2) joined by link 1.
Document two_connected_hosts() {
    Document doc;
    const DeviceId pc1 = add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = add_host(doc, {200.0f, 0.0f});
    REQUIRE(connect(doc, pc1, pc2));
    return doc;
}

} // namespace

TEST_CASE("each frame's change is one step", "[designer][history]") {
    Document doc = two_connected_hosts();
    EditHistory history;
    reset_history(history, doc);
    const Document opened = doc;

    // A frame with no change records nothing.
    CHECK(!record_edits(history, doc, std::nullopt));
    CHECK(!can_undo_edit(history));

    REQUIRE(netsim::design::rename_device(doc, DeviceId{1}, "Server"));
    CHECK(record_edits(history, doc, std::nullopt));
    const Document renamed = doc;

    REQUIRE(undo_edit(history, doc));
    CHECK(doc == opened);
    // Undo is not itself a change to record.
    CHECK(!record_edits(history, doc, std::nullopt));
    REQUIRE(redo_edit(history, doc));
    CHECK(doc == renamed);
}

TEST_CASE("a drag is recorded when it ends", "[designer][history]") {
    Document doc = two_connected_hosts();
    EditHistory history;
    reset_history(history, doc);
    const Document before = doc;

    // Every frame of the drag moves PC-1; none is a step while it lasts.
    for (int frame = 1; frame <= 20; ++frame) {
        const float x = 8.0f * static_cast<float>(frame);
        REQUIRE(move_device(doc, DeviceId{1}, {x, 40.0f}));
        CHECK(!record_edits(history, doc, DeviceId{1}));
    }
    // The button is released: one step.
    CHECK(record_edits(history, doc, std::nullopt));
    CHECK(history.steps.past.size() == 1);
    REQUIRE(undo_edit(history, doc));
    CHECK(doc == before);
}

TEST_CASE("a drag that ends where it began is not a step", "[designer][history]") {
    Document doc = two_connected_hosts();
    EditHistory history;
    reset_history(history, doc);
    REQUIRE(move_device(doc, DeviceId{1}, {80.0f, 80.0f}));
    CHECK(!record_edits(history, doc, DeviceId{1}));
    REQUIRE(move_device(doc, DeviceId{1}, {0.0f, 0.0f}));
    CHECK(!record_edits(history, doc, std::nullopt));
    CHECK(!can_undo_edit(history));
}

TEST_CASE("another change during a drag is a step of its own", "[designer][history]") {
    Document doc = two_connected_hosts();
    EditHistory history;
    reset_history(history, doc);
    const Document before = doc;

    // The click that starts dragging PC-1 also commits PC-2's new name.
    REQUIRE(netsim::design::rename_device(doc, DeviceId{2}, "Server"));
    REQUIRE(move_device(doc, DeviceId{1}, {40.0f, 40.0f}));
    CHECK(record_edits(history, doc, DeviceId{1}));
    REQUIRE(move_device(doc, DeviceId{1}, {80.0f, 40.0f}));
    CHECK(record_edits(history, doc, std::nullopt));
    const Document after = doc;
    CHECK(history.steps.past.size() == 2);

    // The first undo puts PC-1 back, the second PC-2's name.
    REQUIRE(undo_edit(history, doc));
    const netsim::DeviceConfig* pc2 = netsim::design::find_device(doc, DeviceId{2});
    REQUIRE(pc2 != nullptr);
    CHECK(pc2->name == "Server");
    CHECK(doc.positions.at(DeviceId{1}) == Position{0.0f, 0.0f});
    REQUIRE(undo_edit(history, doc));
    CHECK(doc == before);
    REQUIRE(redo_edit(history, doc));
    REQUIRE(redo_edit(history, doc));
    CHECK(doc == after);
}

TEST_CASE("undoing back to the saved design counts as saved", "[designer][history]") {
    Document doc = two_connected_hosts();
    DocumentFile file;
    mark_saved(file, doc, "lab.json");
    EditHistory history;
    reset_history(history, doc);

    add_host(doc, {0.0f, 200.0f});
    record_edits(history, doc, std::nullopt);
    CHECK(has_unsaved_changes(doc, file));

    REQUIRE(undo_edit(history, doc));
    CHECK(!has_unsaved_changes(doc, file));
    REQUIRE(redo_edit(history, doc));
    CHECK(has_unsaved_changes(doc, file));
}

TEST_CASE("opening a design forgets the history", "[designer][history]") {
    Document doc = two_connected_hosts();
    EditHistory history;
    reset_history(history, doc);
    add_host(doc, {0.0f, 200.0f});
    record_edits(history, doc, std::nullopt);
    REQUIRE(undo_edit(history, doc));
    REQUIRE(can_redo_edit(history));

    const Document opened = Document{};
    reset_history(history, opened);
    CHECK(!can_undo_edit(history));
    CHECK(!can_redo_edit(history));
    CHECK(!record_edits(history, opened, std::nullopt));
}

TEST_CASE("a selection that an undo removed is dropped", "[designer][history]") {
    const Document doc = two_connected_hosts();
    CHECK(existing_item(doc, device_item(DeviceId{1})) == device_item(DeviceId{1}));
    CHECK(existing_item(doc, link_item(LinkId{1})) == link_item(LinkId{1}));
    CHECK(existing_item(doc, Item{}) == Item{});
    CHECK(existing_item(doc, device_item(DeviceId{9})) == Item{});
    CHECK(existing_item(doc, link_item(LinkId{9})) == Item{});
}
