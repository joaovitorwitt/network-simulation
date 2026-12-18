#pragma once

// Undo and redo (#74): a history of whole copies of the document (ADR-0011).
//
// Each step keeps the document as it was before the change: undoing puts that
// copy back. Keeping whole copies, instead of "the inverse of each operation",
// means there is nothing to get wrong per operation: a removed device comes
// back with its cables, names, addresses and ids exactly as they were, because
// the copy simply has them. Designs are small (a few dozen devices), so 200
// copies cost little memory. This is the memento pattern: the history stores
// snapshots of the document without knowing what is inside them.
//
//     History history;
//     Document before = doc;                       // the state the user sees
//     rename_device(doc, pc1, "Server");           // one user action
//     record_if_changed(history, before, doc);     // one step
//     undo(history, doc);                          // doc == before again
//     redo(history, doc);                          // "Server" again
//
// One user action is one step. The editor decides what an action is: a whole
// drag of a device, not each frame of it; a committed text field, not each
// key. A refused operation changes nothing, so record_if_changed records
// nothing for it.
//
//     past:    [oldest ... newest]   undo takes the newest
//     future:  [... next redo]       redo takes the last; a new step clears it

#include <netsim/design/document.hpp>

#include <cstddef>
#include <vector>

namespace netsim::design {

// The most steps the history keeps; recording one more drops the oldest.
inline constexpr std::size_t MaxUndoSteps = 200;

struct History {
    // The documents before each step, oldest first.
    std::vector<Document> past;
    // The documents undone, the next redo last.
    std::vector<Document> future;
};

// Records a step: before is the document as it was before the change. Clears
// the redo list (a new edit starts a new branch, and the old one is gone), and
// drops the oldest step when there are more than MaxUndoSteps.
void record(History& history, Document before);

// Records a step only when the document changed: before != doc. Returns
// whether it recorded one.
bool record_if_changed(History& history, const Document& before, const Document& doc);

[[nodiscard]] bool can_undo(const History& history);
[[nodiscard]] bool can_redo(const History& history);

// Puts back the document as it was before the newest step, and keeps the
// current one for redo. Returns false, changing nothing, when there is nothing
// to undo.
bool undo(History& history, Document& doc);

// Puts back the document the last undo replaced. Returns false, changing
// nothing, when there is nothing to redo.
bool redo(History& history, Document& doc);

// Forgets every step (a design was opened or created).
void clear(History& history);

} // namespace netsim::design
