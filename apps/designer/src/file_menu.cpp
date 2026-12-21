#include "file_menu.hpp"

#include <engine/core/types.hpp>
#include <engine/platform/file_dialog.hpp>
#include <engine/platform/paths.hpp>
#include <engine/platform/window.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/simulation.hpp>

#include <imgui.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app.hpp"
#include "canvas_panel.hpp"
#include "canvas_view.hpp"
#include "document_file.hpp"
#include "edit_history.hpp"
#include "example_designs.hpp"
#include "frames_panel.hpp"
#include "properties.hpp"
#include "run_panel.hpp"

namespace netsim::designer {

namespace {

using engine::platform::FileDialogOutcome;
using engine::platform::FileDialogResult;
using engine::platform::FileFilter;

// The numbers given to the dialogs, to know what an answer is for.
constexpr engine::u32 OpenRequest = 1;
constexpr engine::u32 SaveAsRequest = 2;
constexpr engine::u32 ExportRequest = 3;

// ImGui identifies popups by their title.
constexpr const char* QuestionPopup = "Unsaved changes";
constexpr const char* ErrorPopup = "Error";
constexpr const char* InterfacePopup = "Export capture";

// What a Save As dialog proposes for a design that has no file yet, and the
// Export dialog for a capture.
constexpr std::string_view DefaultDesignName = "design.json";
constexpr std::string_view DefaultCaptureName = "capture.pcap";

constexpr std::array DesignFilters{
    FileFilter{.name = "Network designs (*.json)", .pattern = "json"},
    FileFilter{.name = "All files", .pattern = "*"},
};
constexpr std::array CaptureFilters{
    FileFilter{.name = "Packet captures (*.pcap)", .pattern = "pcap"},
    FileFilter{.name = "All files", .pattern = "*"},
};

bool changed(const App& app) {
    return has_unsaved_changes(app.document, app.file);
}

void show_error(App& app, const std::string& message) {
    app.file_menu.error = message;
    app.file_menu.open_error = true;
    app.status = StatusMessage{.text = message, .is_error = true};
}

void show_status(App& app, const std::string& text) {
    app.status = StatusMessage{.text = text, .is_error = false};
}

// Replaces the document and forgets everything the panels remembered about
// the old one (selection, text being typed, frames, ping choices, undo steps).
void replace_document(App& app, design::Document doc, std::string_view path) {
    app.document = std::move(doc);
    mark_saved(app.file, app.document, path);
    reset_history(app.history, app.document);
    app.canvas = CanvasState{};
    app.properties = PropertiesState{};
    app.problems = ProblemList{};
    app.frames = FramesPanelState{};
    app.run_panel = RunPanelState{};
}

// File > Examples: the design opens as a new, unsaved one, so Save asks for a
// name and the example's file is never overwritten by accident.
void open_example(App& app, const std::string& path) {
    Result<design::Document> loaded = load_design(path);
    if (!loaded) {
        // The current document stays as it was.
        show_error(app, loaded.error().message);
        return;
    }
    replace_document(app, std::move(loaded.value()), "");
    app.canvas.center_on_design = true;
    show_status(app, "Opened the example " + file_name(path));
}

void show_open_dialog(App& app) {
    app.file_menu.dialog_open = true;
    engine::platform::show_open_file_dialog(*app.platform, app.window, DesignFilters, app.file.path,
                                            OpenRequest);
}

void show_save_as_dialog(App& app) {
    app.file_menu.dialog_open = true;
    const std::string_view location =
        app.file.path.empty() ? DefaultDesignName : std::string_view{app.file.path};
    engine::platform::show_save_file_dialog(*app.platform, app.window, DesignFilters, location,
                                            SaveAsRequest);
}

// Carries out an action once the unsaved changes are dealt with.
void perform(App& app, FileAction action) {
    switch (action) {
        case FileAction::New:
            replace_document(app, design::Document{}, "");
            show_status(app, "New design");
            break;
        case FileAction::Open:
            show_open_dialog(app);
            break;
        case FileAction::OpenExample:
            open_example(app, app.file_menu.pending_example);
            break;
        case FileAction::Exit:
            app.running = false;
            break;
    }
}

// New, Open or Exit, from the menu, a shortcut or the window's close button.
void request(App& app, FileAction action) {
    // One thing at a time: a dialog is open, or the question is waiting.
    if (app.file_menu.dialog_open || app.file_menu.pending.has_value()) {
        return;
    }
    // New and Open would throw the run away with its document (ADR-0009).
    if ((action != FileAction::Exit) && app.run.has_value()) {
        return;
    }
    if (step_on_request(changed(app)) == NextStep::Ask) {
        app.file_menu.pending = action;
        app.file_menu.open_question = true;
    } else {
        perform(app, action);
    }
}

// Saves to path; on failure shows why and returns false.
bool save_to(App& app, const std::string& path) {
    const Result<void> saved = save_design(app.document, path);
    if (!saved) {
        show_error(app, saved.error().message);
        return false;
    }
    mark_saved(app.file, app.document, path);
    show_status(app, "Saved " + file_name(path));
    return true;
}

void save(App& app) {
    if (app.file_menu.dialog_open) {
        return;
    }
    if (app.file.path.empty()) {
        show_save_as_dialog(app);
    } else {
        // A copy: save_to() changes app.file.path.
        const std::string path = app.file.path;
        static_cast<void>(save_to(app, path));
    }
}

void save_as(App& app) {
    if (!app.file_menu.dialog_open) {
        show_save_as_dialog(app);
    }
}

void export_capture(App& app, std::optional<LinkId> link) {
    if (app.file_menu.dialog_open || !app.run.has_value()) {
        return;
    }
    app.file_menu.export_interface.reset();
    app.file_menu.export_link = link;
    app.file_menu.dialog_open = true;
    engine::platform::show_save_file_dialog(*app.platform, app.window, CaptureFilters,
                                            DefaultCaptureName, ExportRequest);
}

// The Export dialog for one interface; it proposes "PC-A-eth0.pcap".
void export_interface_capture(App& app, LinkEndpoint end) {
    if (app.file_menu.dialog_open || !app.run.has_value()) {
        return;
    }
    app.file_menu.export_interface = end;
    app.file_menu.export_link.reset();
    app.file_menu.dialog_open = true;
    const std::string name = interface_capture_name(app.document, end);
    engine::platform::show_save_file_dialog(*app.platform, app.window, CaptureFilters, name,
                                            ExportRequest);
}

// File > Export capture, one interface: first ask which one.
void choose_capture_interface(App& app) {
    if (app.file_menu.dialog_open || !app.run.has_value()) {
        return;
    }
    app.file_menu.interface_choice = default_capture_interface(app.document, app.canvas.selection);
    app.file_menu.open_interface_choice = true;
}

void answer_question(App& app, UnsavedAnswer answer) {
    if (!app.file_menu.pending.has_value()) {
        return;
    }
    const FileAction action = *app.file_menu.pending;
    switch (step_on_answer(answer, !app.file.path.empty())) {
        case NextStep::Proceed:
            app.file_menu.pending.reset();
            perform(app, action);
            break;
        case NextStep::Save: {
            app.file_menu.pending.reset();
            const std::string path = app.file.path;
            if (save_to(app, path)) {
                perform(app, action);
            }
            break;
        }
        case NextStep::SaveAs:
            // The action stays pending until the dialog answers.
            show_save_as_dialog(app);
            break;
        case NextStep::Ask:
        case NextStep::Stop:
            app.file_menu.pending.reset();
            break;
    }
}

void open_file(App& app, const std::string& path) {
    Result<design::Document> loaded = load_design(path);
    if (!loaded) {
        // The current document stays as it was.
        show_error(app, loaded.error().message);
        return;
    }
    replace_document(app, std::move(loaded.value()), path);
    app.canvas.center_on_design = true;
    show_status(app, "Opened " + file_name(path));
}

void write_export(App& app, const std::string& path) {
    // The run may have been stopped while the dialog was open.
    if (!app.run.has_value()) {
        show_error(app, "Nothing exported: the run was stopped, so its frames are gone.");
        return;
    }
    const std::vector<std::uint8_t> bytes =
        app.file_menu.export_interface.has_value()
            ? interface_capture_file(app.run->simulation, *app.file_menu.export_interface)
            : capture_file(transmissions(app.run->simulation), app.file_menu.export_link);
    const Result<void> written = write_capture(path, bytes);
    if (!written) {
        show_error(app, written.error().message);
        return;
    }
    show_status(app, "Exported the capture to " + file_name(path));
}

void handle_dialog_result(App& app, const FileDialogResult& result) {
    app.file_menu.dialog_open = false;
    if (result.outcome != FileDialogOutcome::Chosen) {
        // Whatever waited for this dialog does not happen.
        app.file_menu.pending.reset();
        if (result.outcome == FileDialogOutcome::Failed) {
            std::string message = result.error;
#ifdef __linux__
            message += ". On Linux, file dialogs need zenity or xdg-desktop-portal.";
#endif
            show_error(app, message);
        }
        return;
    }

    switch (result.request) {
        case OpenRequest:
            open_file(app, result.path);
            break;
        case SaveAsRequest: {
            const std::optional<FileAction> pending = app.file_menu.pending;
            app.file_menu.pending.reset();
            if (save_to(app, with_extension(result.path, DesignExtension)) && pending.has_value()) {
                perform(app, *pending);
            }
            break;
        }
        case ExportRequest:
            write_export(app, with_extension(result.path, CaptureExtension));
            break;
        default:
            break;
    }
}

// A popup opened at the center of the window, the first time it appears.
void center_next_popup() {
    const ImGuiViewport& viewport = *ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport.GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
}

void draw_question(App& app) {
    if (app.file_menu.open_question) {
        ImGui::OpenPopup(QuestionPopup);
        app.file_menu.open_question = false;
    }
    center_next_popup();
    // Modal: the rest of the interface ignores the mouse and the keyboard
    // until the question is answered. No close button (nullptr): Cancel is
    // the way out, also with Escape.
    if (!ImGui::BeginPopupModal(QuestionPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const FileAction action = app.file_menu.pending.value_or(FileAction::Exit);
    ImGui::TextUnformatted(unsaved_question(app.file, action).c_str());
    ImGui::TextUnformatted("Your changes are lost if you don't save them.");
    ImGui::Spacing();

    std::optional<UnsavedAnswer> answer;
    if (ImGui::Button("Save")) {
        answer = UnsavedAnswer::Save;
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
        answer = UnsavedAnswer::Discard;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        answer = UnsavedAnswer::Cancel;
    }
    if (answer.has_value()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    // After EndPopup: the answer may open another window (an error).
    if (answer.has_value()) {
        answer_question(app, *answer);
    }
}

void draw_error(App& app) {
    if (app.file_menu.open_error) {
        ImGui::OpenPopup(ErrorPopup);
        app.file_menu.open_error = false;
    }
    center_next_popup();
    if (!ImGui::BeginPopupModal(ErrorPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    // Long messages (a JSON error with its place) wrap at a readable width.
    constexpr float WrapWidthInFonts = 32.0f;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * WrapWidthInFonts);
    ImGui::TextUnformatted(app.file_menu.error.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// "Capture on which interface?", with the interfaces in a drop-down list.
void draw_interface_choice(App& app) {
    FileMenuState& menu = app.file_menu;
    if (menu.open_interface_choice) {
        ImGui::OpenPopup(InterfacePopup);
        menu.open_interface_choice = false;
    }
    center_next_popup();
    if (!ImGui::BeginPopupModal(InterfacePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::TextUnformatted("Capture on which interface?");
    ImGui::TextUnformatted("Each frame once, at the time this interface saw it (tcpdump -i).");
    ImGui::Spacing();

    const std::string preview = menu.interface_choice.has_value()
                                    ? interface_label(app.document, *menu.interface_choice)
                                    : std::string{"(the design has no interfaces)"};
    constexpr float ComboWidthInFonts = 16.0f;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * ComboWidthInFonts);
    if (ImGui::BeginCombo("Interface", preview.c_str())) {
        for (const LinkEndpoint end : capture_interfaces(app.document)) {
            const bool chosen = menu.interface_choice == end;
            // The label alone could repeat (two devices with one name): ## adds
            // a hidden part that keeps ImGui's ids apart.
            const std::string id = interface_label(app.document, end) + "##" +
                                   std::to_string(end.device.value) + "." +
                                   std::to_string(end.interface_index);
            if (ImGui::Selectable(id.c_str(), chosen)) {
                menu.interface_choice = end;
            }
            if (chosen) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::Spacing();

    std::optional<LinkEndpoint> chosen;
    bool close = false;
    ImGui::BeginDisabled(!menu.interface_choice.has_value());
    if (ImGui::Button("Export...")) {
        chosen = menu.interface_choice;
        close = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        close = true;
    }
    if (close) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    // After EndPopup, as in draw_question(): the file dialog comes next.
    if (chosen.has_value()) {
        export_interface_capture(app, *chosen);
    }
}

void handle_shortcuts(App& app) {
    // RouteGlobal: they work whichever panel has focus, but not under a modal
    // window (the question, the error).
    // ImGui's key chords are plain ints combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, ImGuiInputFlags_RouteGlobal)) {
        request(app, FileAction::New);
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, ImGuiInputFlags_RouteGlobal)) {
        request(app, FileAction::Open);
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal)) {
        save(app);
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, ImGuiInputFlags_RouteGlobal)) {
        save_as(app);
    }
    // NOLINTEND(bugprone-signed-bitwise)
}

void update_window_title(App& app) {
    const std::string title = window_title(app.file, changed(app));
    if (title != app.file_menu.shown_title) {
        engine::platform::set_window_title(*app.window, title.c_str());
        app.file_menu.shown_title = title;
    }
}

} // namespace

void draw_file_menu_items(App& app) {
    const bool free = !app.file_menu.dialog_open;
    const bool editing = !app.run.has_value();
    if (ImGui::MenuItem("New", "Ctrl+N", false, free && editing)) {
        request(app, FileAction::New);
    }
    if (ImGui::MenuItem("Open...", "Ctrl+O", false, free && editing)) {
        request(app, FileAction::Open);
    }
    if (ImGui::BeginMenu("Examples", free && editing)) {
        for (const ExampleDesign& example : ExampleDesigns) {
            const std::string title{example.title};
            if (ImGui::MenuItem(title.c_str())) {
                app.file_menu.pending_example = engine::platform::executable_directory() +
                                                "examples/" + std::string{example.file};
                request(app, FileAction::OpenExample);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", std::string{example.hint}.c_str());
            }
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Save", "Ctrl+S", false, free)) {
        save(app);
    }
    if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S", false, free)) {
        save_as(app);
    }
    ImGui::Separator();
    // A capture exists only while the run does: Stop throws it away.
    const bool running = free && app.run.has_value();
    const bool link_selected = app.canvas.selection.kind == ItemKind::Link;
    if (ImGui::MenuItem("Export capture, all links...", nullptr, false, running)) {
        export_capture(app, std::nullopt);
    }
    if (ImGui::MenuItem("Export capture, selected link...", nullptr, false,
                        running && link_selected)) {
        export_capture(app, app.canvas.selection.link);
    }
    // With a switch, the one to open in Wireshark: each frame once.
    if (ImGui::MenuItem("Export capture, one interface...", nullptr, false, running)) {
        choose_capture_interface(app);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Exit", "Alt+F4")) {
        request(app, FileAction::Exit);
    }
}

void update_file_commands(App& app) {
    // The window's close button and Alt+F4 ask, like File > Exit. The flag
    // stays set until the program clears it.
    if (app.input.quit_requested) {
        app.input.quit_requested = false;
        request(app, FileAction::Exit);
    }
    for (const FileDialogResult& result :
         engine::platform::take_file_dialog_results(*app.platform)) {
        handle_dialog_result(app, result);
    }
    handle_shortcuts(app);
    draw_question(app);
    draw_interface_choice(app);
    draw_error(app);
    update_window_title(app);
}

} // namespace netsim::designer
