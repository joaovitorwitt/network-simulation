#pragma once

// The Edit menu: Undo and Redo (#74), with Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z.
// What counts as one step is decided in edit_history.hpp.
//
// Both are off during a run (the design cannot change then, ADR-0009), while
// a device is being dragged, and, for the keys, while a text field has the
// keyboard: there Ctrl+Z belongs to the field, which undoes its own typing.

namespace netsim::designer {

struct App;

// Draws the Edit menu's items inside the main menu bar's "Edit" menu.
void draw_edit_menu_items(App& app);

// Records this frame's change as an undo step and handles the shortcuts. Call
// once per frame, after every panel that can edit the document.
void update_edit_history(App& app);

} // namespace netsim::designer
