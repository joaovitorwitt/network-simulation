#pragma once

// The operating system's Open and Save dialogs.
//
//     const FileFilter filters[] = {{.name = "Designs", .pattern = "json"}};
//     show_save_file_dialog(platform, &window, filters, "design.json", SaveRequest);
//     ...
//     // Later, once per frame, on the main thread:
//     for (const FileDialogResult& result : take_file_dialog_results(platform)) {
//         if (result.request == SaveRequest && result.outcome == FileDialogOutcome::Chosen) {
//             save(result.path);
//         }
//     }
//
// A dialog does not block the program: show_*() returns at once, and the
// answer arrives later. SDL may deliver it from another thread, so the
// platform puts it in a queue protected by a mutex, and the application takes
// it from there on its own thread, when it is ready (once a frame).
//
// On Linux, SDL needs a desktop portal (xdg-desktop-portal) or the zenity
// program to show the dialog. Without either, the result has outcome Failed.

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/types.hpp"
#include "engine/platform/platform.hpp"
#include "engine/platform/window.hpp"

namespace engine::platform {

// One line of the dialog's file type list. pattern lists extensions without the
// dot, separated by ';' ("json", "pcap;pcapng"), or "*" for every file.
struct FileFilter {
    const char* name;
    const char* pattern;
};

enum class FileDialogOutcome : u8 {
    Chosen,    // path holds the file the user picked or typed
    Cancelled, // the user closed the dialog without choosing
    Failed,    // no dialog could be shown; error says why
};

struct FileDialogResult {
    // The number the application passed to show_*(), to tell its dialogs apart.
    u32 request = 0;
    FileDialogOutcome outcome = FileDialogOutcome::Cancelled;
    std::string path;  // UTF-8, when Chosen
    std::string error; // when Failed
};

// Shows a dialog to pick one existing file. window, if not null, is the
// dialog's parent: the dialog stays in front of it. default_location may be
// empty, a folder or a file. The filters are copied.
void show_open_file_dialog(Platform& platform, const Window* window,
                           std::span<const FileFilter> filters, std::string_view default_location,
                           u32 request);

// Shows a dialog to choose a file name to save to, new or existing. Same
// arguments as show_open_file_dialog. The dialog may already have asked
// whether to replace an existing file.
void show_save_file_dialog(Platform& platform, const Window* window,
                           std::span<const FileFilter> filters, std::string_view default_location,
                           u32 request);

// The answers that arrived since the last call, oldest first. Call it from the
// main thread.
[[nodiscard]] std::vector<FileDialogResult> take_file_dialog_results(Platform& platform);

} // namespace engine::platform
