#pragma once

// The editor's side of undo and redo (#74), with no ImGui, so designer_tests
// can check it without a window. design::History stores the steps; this file
// decides what one step is.
//
// The editor does not tell the history about each operation. Once a frame it
// compares the document with `base`, the document as of the last step, and
// records any difference as one step:
//
//     frame:  panels edit app.document  ->  record_edits(history, app.document, drag)
//
// A frame holds at most one user action (a click, a committed field, a menu
// item), so every action becomes its own step, and nothing can be forgotten:
// an operation added later is recorded without touching this code. A refused
// operation changes nothing, so it records nothing.
//
// A drag of a device is the exception: it changes the document on every frame
// the mouse moves, but it is one action. While it lasts, the dragged device's
// position is left out of the comparison; when the button is released, the
// whole move becomes one step, and a drag that ends where it began records
// nothing.

#include <netsim/design/document.hpp>
#include <netsim/design/history.hpp>
#include <netsim/network_config.hpp>

#include <optional>

#include "canvas_view.hpp"

namespace netsim::designer {

struct EditHistory {
    design::History steps;
    // The document as of the last recorded step, undo or redo: the next change
    // is measured from it.
    design::Document base;
};

// Starts a fresh history for doc (a design was opened or created).
void reset_history(EditHistory& history, const design::Document& doc);

// Records the change since the last step as one step, if there is one.
// dragged is the device being dragged, if any: its position does not count
// until the drag ends. Returns whether a step was recorded.
bool record_edits(EditHistory& history, const design::Document& doc,
                  std::optional<DeviceId> dragged);

// Undo and redo one step. Return false, changing nothing, when there is
// nothing to undo or redo. Call record_edits first, so a change not yet
// recorded is not lost.
bool undo_edit(EditHistory& history, design::Document& doc);
bool redo_edit(EditHistory& history, design::Document& doc);

[[nodiscard]] bool can_undo_edit(const EditHistory& history);
[[nodiscard]] bool can_redo_edit(const EditHistory& history);

// item, if it is still in the document, otherwise nothing: after an undo, the
// selected device may no longer exist.
[[nodiscard]] Item existing_item(const design::Document& doc, const Item& item);

} // namespace netsim::designer
