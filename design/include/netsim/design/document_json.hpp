#pragma once

// Design files: a Document as JSON text and back (ADR-0010). The format is
// described, with an example, in docs/design-format.md.
//
//     Result<std::string> text = document_to_json(doc);
//     if (text) { /* write text.value() to a file */ }
//
//     Result<Document> loaded = document_from_json(text_read_from_file, "lab.json");
//     if (!loaded) { show(loaded.error().message); }
//     // "lab.json: links[0].a.device: no device has id 99"
//
// Writing. The same document always gives the same text, byte for byte: the
// fields come in a fixed order, devices and links in the order of their lists,
// and optional fields that are empty are left out. Designs kept in git then
// show only what really changed.
//
// Reading. A file is untrusted input: it may come from anyone, be cut short or
// be edited by hand. Everything is checked, and the first problem is returned
// with the file name and the place of the value, as engine::data reports it.
// Refused: text that is not JSON, a format_version other than 1, missing,
// unknown or repeated fields, values of the wrong type or out of range, ids used
// twice, next ids not larger than every id in use, and a link end that names a
// device or interface that does not exist.
//
// Accepted: anything a Document can hold, even when validate() reports it as an
// error in the network, such as two interfaces with the same MAC address or a
// link whose two ends are on one device. The editor then opens the file and
// shows the problem, so the user can fix it. Only what a Document cannot
// represent is refused.
//
// engine::core::Result meets netsim::Result here; only netsim::Result is
// exposed, so callers never see the engine.

#include <netsim/design/document.hpp>
#include <netsim/result.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace netsim::design {

// The version written to every file, and the only one read.
inline constexpr std::int64_t DesignFormatVersion = 1;

// The document as JSON text, indented with two spaces, ending with a newline.
// Before returning, the text is read back and must give the same document, so
// every file written can be opened again. Fails, with a message that begins
// "cannot save: ", when the document holds what a file cannot: a position that
// is not a finite number, a link end on a device or interface that does not
// exist, two devices with one id, and so on. The operations in document.hpp
// never build such a document.
[[nodiscard]] Result<std::string> document_to_json(const Document& doc);

// Reads a document from JSON text. source_name begins every error message
// (usually the file name).
[[nodiscard]] Result<Document> document_from_json(std::string_view text,
                                                  std::string_view source_name);

} // namespace netsim::design
