#pragma once

// The file behind the design being edited: where it is saved, whether it has
// changed since, and what happens to unsaved changes when the user opens
// another design, starts a new one or exits (ADR-0010).
//
//     DocumentFile file{};                  // a new design, never saved
//     ... the user edits app.document ...
//     has_unsaved_changes(doc, file)        // true: the title shows '*'
//     save_design(doc, "lab")               // writes lab.json
//     mark_saved(file, doc, "lab.json")     // now false again
//
// Changed means "different from the copy last saved or opened", not "edited
// since": renaming PC-1 to X and back to PC-1 leaves nothing to save. Adding a
// host and deleting it does count, because the next free id has moved on and
// the file would not be the same.
//
// The question asked before discarding changes is a small state machine
// written as two pure functions, so tests can check every path without a
// window: step_on_request() when the user asks for New, Open or Exit, and
// step_on_answer() when they answer Save, Discard or Cancel.

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/simulation.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "canvas_view.hpp"

namespace netsim::designer {

inline constexpr std::string_view DesignExtension = ".json";
inline constexpr std::string_view CaptureExtension = ".pcap";
// The name shown for a design that has no file yet.
inline constexpr std::string_view UntitledName = "Untitled";
inline constexpr std::string_view ProgramName = "netsim designer";

struct DocumentFile {
    // UTF-8, as the dialog gave it (with the extension added). Empty while the
    // design has never been saved or opened.
    std::string path;
    // The document as it was last saved or opened.
    design::Document saved{};
};

[[nodiscard]] bool has_unsaved_changes(const design::Document& doc, const DocumentFile& file);

// Records that doc is now what the file at path holds.
void mark_saved(DocumentFile& file, const design::Document& doc, std::string_view path);

// The last part of a path ("lab.json" for "C:\work\lab.json" or
// "/home/ana/lab.json"), or UntitledName for an empty path.
[[nodiscard]] std::string file_name(std::string_view path);

// path, with extension (".json") added when its file name has none: "lab"
// becomes "lab.json"; "lab.json", "lab.v2.json" and "notes.txt" stay as they
// are. A dot that only starts the name (".hidden") is not an extension.
[[nodiscard]] std::string with_extension(std::string_view path, std::string_view extension);

// "lab.json* - netsim designer": the file name, '*' when there is something
// to save, then the program.
[[nodiscard]] std::string window_title(const DocumentFile& file, bool changed);

// --- Unsaved changes ---------------------------------------------------------

// The actions that throw the current document away (OpenExample: File > Examples).
enum class FileAction : std::uint8_t { New, Open, OpenExample, Exit };

enum class UnsavedAnswer : std::uint8_t { Save, Discard, Cancel };

enum class NextStep : std::uint8_t {
    Proceed, // carry out the action now
    Ask,     // ask Save, Discard or Cancel first
    Save,    // save to the current file; carry out the action if that worked
    SaveAs,  // ask for a file name, save; carry out the action if both worked
    Stop,    // drop the action, change nothing
};

// What to do when the user asks for an action: ask first only if there are
// unsaved changes.
[[nodiscard]] NextStep step_on_request(bool changed);

// What to do with the user's answer. Save needs a file name: a design that has
// never been saved asks for one (SaveAs).
[[nodiscard]] NextStep step_on_answer(UnsavedAnswer answer, bool has_path);

// "Save the changes to lab.json before opening another design?"
[[nodiscard]] std::string unsaved_question(const DocumentFile& file, FileAction action);

// --- Files ---------------------------------------------------------------------

// Writes doc as JSON to path. Errors name the file.
[[nodiscard]] Result<void> save_design(const design::Document& doc, std::string_view path);

// Reads a design file. On error nothing is returned, so the caller keeps the
// document it has; the message names the file and the problem.
[[nodiscard]] Result<design::Document> load_design(std::string_view path);

// The frames of a run as a pcap file: those on one link, or on every link
// when link is empty (pcap.hpp).
[[nodiscard]] std::vector<std::uint8_t> capture_file(std::span<const Transmission> record,
                                                     std::optional<LinkId> link);

// --- Capture on one interface (#70) -------------------------------------------
//
// With a switch, "every link" lists a frame once per cable it crosses. A
// capture on one interface shows each frame once, at the times that interface
// saw it, as tcpdump -i on that device would (capture_interface() in pcap.hpp).

// The frames the interface saw so far, as a pcap file. Frames still on their
// way to it are left out: they have not arrived at the run's current time.
[[nodiscard]] std::vector<std::uint8_t> interface_capture_file(const Simulation& sim,
                                                               LinkEndpoint end);

// Every interface of every device, in the order of the design: the choices
// of File > Export capture, one interface.
[[nodiscard]] std::vector<LinkEndpoint> capture_interfaces(const design::Document& doc);

// "PC-A eth0", or "SW-1 port5 (no cable)".
[[nodiscard]] std::string interface_label(const design::Document& doc, LinkEndpoint end);

// The file name the Export dialog proposes: "PC-A-eth0.pcap". Characters that
// some systems refuse in a file name (/ \ : * ? " < > | and spaces) become '-'.
[[nodiscard]] std::string interface_capture_name(const design::Document& doc, LinkEndpoint end);

// The interface the export proposes: the first end of the selected link; the
// selected device's first interface with a cable (its first one if none has);
// with nothing selected, the design's first interface. Empty when the design
// has no interface at all.
[[nodiscard]] std::optional<LinkEndpoint> default_capture_interface(const design::Document& doc,
                                                                    const Item& selection);

// Writes bytes to path. Errors name the file.
[[nodiscard]] Result<void> write_capture(std::string_view path,
                                         std::span<const std::uint8_t> bytes);

} // namespace netsim::designer
