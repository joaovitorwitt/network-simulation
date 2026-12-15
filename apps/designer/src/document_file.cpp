#include "document_file.hpp"

#include <engine/core/file.hpp>
#include <engine/core/result.hpp>
#include <engine/core/types.hpp>
#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace netsim::designer {

bool has_unsaved_changes(const design::Document& doc, const DocumentFile& file) {
    return doc != file.saved;
}

void mark_saved(DocumentFile& file, const design::Document& doc, std::string_view path) {
    file.path = path;
    file.saved = doc;
}

namespace {

// Where the file name starts: after the last separator. Windows accepts both
// '\' and '/'; on Linux and macOS a '\' inside a name is rare enough to treat
// the same way.
std::size_t name_start(std::string_view path) {
    const std::size_t separator = path.find_last_of("/\\");
    return (separator == std::string_view::npos) ? 0 : separator + 1;
}

} // namespace

std::string file_name(std::string_view path) {
    if (path.empty()) {
        return std::string{UntitledName};
    }
    return std::string{path.substr(name_start(path))};
}

std::string with_extension(std::string_view path, std::string_view extension) {
    const std::string_view name = path.substr(name_start(path));
    const std::size_t dot = name.rfind('.');
    // A dot at position 0 starts a hidden file's name on Linux and macOS.
    const bool has_extension = (dot != std::string_view::npos) && (dot > 0);
    std::string result{path};
    if (!has_extension) {
        result += extension;
    }
    return result;
}

std::string window_title(const DocumentFile& file, bool changed) {
    std::string title = file_name(file.path);
    if (changed) {
        title += '*';
    }
    title += " - ";
    title += ProgramName;
    return title;
}

NextStep step_on_request(bool changed) {
    return changed ? NextStep::Ask : NextStep::Proceed;
}

NextStep step_on_answer(UnsavedAnswer answer, bool has_path) {
    switch (answer) {
        case UnsavedAnswer::Save:
            return has_path ? NextStep::Save : NextStep::SaveAs;
        case UnsavedAnswer::Discard:
            return NextStep::Proceed;
        case UnsavedAnswer::Cancel:
            return NextStep::Stop;
    }
    return NextStep::Stop;
}

namespace {

std::string_view action_phrase(FileAction action) {
    switch (action) {
        case FileAction::New:
            return "starting a new design";
        case FileAction::Open:
            return "opening another design";
        case FileAction::Exit:
            return "exiting";
    }
    return "continuing";
}

} // namespace

std::string unsaved_question(const DocumentFile& file, FileAction action) {
    std::string question = "Save the changes to ";
    question += file_name(file.path);
    question += " before ";
    question += action_phrase(action);
    question += '?';
    return question;
}

namespace {

// engine::core::Result and netsim::Result carry the same message; only the
// type differs.
Result<void> to_netsim(const engine::core::Result<void>& result) {
    if (!result) {
        return Error{result.error().message};
    }
    return ok();
}

} // namespace

Result<void> save_design(const design::Document& doc, std::string_view path) {
    const Result<std::string> text = design::document_to_json(doc);
    if (!text) {
        return Error{text.error().message};
    }
    return to_netsim(engine::core::write_text_file(path, text.value()));
}

Result<design::Document> load_design(std::string_view path) {
    const engine::core::Result<std::vector<engine::u8>> bytes = engine::core::read_file(path);
    if (!bytes) {
        return Error{bytes.error().message};
    }
    const std::vector<engine::u8>& data = bytes.value();
    const std::string text(data.begin(), data.end());
    return design::document_from_json(text, file_name(path));
}

std::vector<std::uint8_t> capture_file(std::span<const Transmission> record,
                                       std::optional<LinkId> link) {
    const std::vector<PcapRecord> records =
        link.has_value() ? capture_link(record, *link) : capture_all_links(record);
    return write_pcap(records);
}

Result<void> write_capture(std::string_view path, std::span<const std::uint8_t> bytes) {
    return to_netsim(engine::core::write_file(path, bytes));
}

} // namespace netsim::designer
