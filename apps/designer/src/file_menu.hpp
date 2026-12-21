#pragma once

// The File menu and everything behind it: New, Open, Save, Save As, Export
// capture, Exit, their shortcuts, the question about unsaved changes and the
// operating system's file dialogs (ADR-0010).
//
// A file dialog answers later, maybe frames later (engine/platform/file_dialog.hpp),
// so an action that needs one is remembered here while it is open:
//
//     Open, with changes  -> question -> Save -> Save As dialog -> save -> Open dialog -> load
//
// Each arrow can stop the chain: Cancel in the question, Cancel in a dialog, a
// failed save. Nothing is lost then: the current document stays as it was.

#include <netsim/network_config.hpp>

#include <optional>
#include <string>

#include "document_file.hpp"

namespace netsim::designer {

struct App;

struct FileMenuState {
    // The action waiting for the question or for a Save As to finish.
    std::optional<FileAction> pending;
    // The path of the example File > Examples asked for (FileAction::OpenExample).
    std::string pending_example;
    // Open the "unsaved changes" question this frame.
    bool open_question = false;
    // An operating system dialog is showing: file commands wait for it.
    bool dialog_open = false;
    // What the Export dialog that is open will write: one interface, one link,
    // or every link (both empty).
    std::optional<LinkEndpoint> export_interface;
    std::optional<LinkId> export_link;
    // The "which interface?" window of Export capture, one interface: open it
    // this frame, and the interface it shows as chosen.
    bool open_interface_choice = false;
    std::optional<LinkEndpoint> interface_choice;
    // A failed open, save or export, shown in a window until closed.
    std::string error;
    bool open_error = false;
    // The window title last set, to call the platform only when it changes.
    std::string shown_title;
};

// Draws the File menu's items inside the main menu bar's "File" menu.
void draw_file_menu_items(App& app);

// The keyboard shortcuts (Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S), the
// question and error windows, the answers of file dialogs, the window title,
// and the window's close button. Call once per frame, inside the ImGui frame.
void update_file_commands(App& app);

} // namespace netsim::designer
