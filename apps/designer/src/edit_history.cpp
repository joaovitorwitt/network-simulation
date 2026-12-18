#include "edit_history.hpp"

#include <netsim/design/document.hpp>
#include <netsim/design/history.hpp>
#include <netsim/network_config.hpp>

#include <optional>
#include <utility>

#include "canvas_view.hpp"

namespace netsim::designer {

void reset_history(EditHistory& history, const design::Document& doc) {
    design::clear(history.steps);
    history.base = doc;
}

bool record_edits(EditHistory& history, const design::Document& doc,
                  std::optional<DeviceId> dragged) {
    if (!dragged.has_value()) {
        if (!design::record_if_changed(history.steps, history.base, doc)) {
            return false;
        }
        history.base = doc;
        return true;
    }
    // During a drag: the document as it would be with the device still where
    // the drag started. Another change in the same frames (a field committed
    // by the click that started the drag) is still a step of its own.
    design::Document settled = doc;
    const auto start = history.base.positions.find(*dragged);
    const auto now = settled.positions.find(*dragged);
    if ((start != history.base.positions.end()) && (now != settled.positions.end())) {
        now->second = start->second;
    }
    if (!design::record_if_changed(history.steps, history.base, settled)) {
        return false;
    }
    history.base = std::move(settled);
    return true;
}

bool undo_edit(EditHistory& history, design::Document& doc) {
    if (!design::undo(history.steps, doc)) {
        return false;
    }
    history.base = doc;
    return true;
}

bool redo_edit(EditHistory& history, design::Document& doc) {
    if (!design::redo(history.steps, doc)) {
        return false;
    }
    history.base = doc;
    return true;
}

bool can_undo_edit(const EditHistory& history) {
    return design::can_undo(history.steps);
}

bool can_redo_edit(const EditHistory& history) {
    return design::can_redo(history.steps);
}

Item existing_item(const design::Document& doc, const Item& item) {
    switch (item.kind) {
        case ItemKind::None:
            return item;
        case ItemKind::Device:
            return (design::find_device(doc, item.device) != nullptr) ? item : Item{};
        case ItemKind::Link:
            return (design::find_link(doc, item.link) != nullptr) ? item : Item{};
    }
    return Item{};
}

} // namespace netsim::designer
