#include "run_panel.hpp"

#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "canvas_panel.hpp"
#include "canvas_view.hpp"
#include "run_session.hpp"
#include "text_input.hpp"

namespace netsim::designer {

namespace {

constexpr const char* ProblemsPopup = "Cannot run";

constexpr ImVec4 ErrorColor{1.0f, 0.45f, 0.40f, 1.0f};
constexpr ImVec4 WarningColor{0.95f, 0.80f, 0.35f, 1.0f};

constexpr float SpeedSliderWidth = 160.0f;
constexpr float DeviceListWidth = 120.0f;
constexpr float AddressFieldWidth = 120.0f;

void set_status(StatusMessage& status, std::string text) {
    status = StatusMessage{.text = std::move(text), .is_error = false};
}

void set_error(StatusMessage& status, std::string text) {
    status = StatusMessage{.text = std::move(text), .is_error = true};
}

// The device's name, or "?" if it is not in the design.
const char* device_name(const design::Document& doc, DeviceId device) {
    const DeviceConfig* config = design::find_device(doc, device);
    return (config != nullptr) ? config->name.c_str() : "?";
}

bool has_device(const NetworkConfig& config, DeviceId device) {
    return std::ranges::any_of(
        config.devices, [device](const DeviceConfig& candidate) { return candidate.id == device; });
}

// Puts sensible devices in the "Send a test frame" lists: the first two of
// the network, unless the user's choices are still there.
void choose_default_devices(const NetworkConfig& config, RunPanelState& panel) {
    if (config.devices.empty()) {
        return;
    }
    if (!has_device(config, panel.send_from)) {
        panel.send_from = config.devices.front().id;
    }
    if (!has_device(config, panel.send_to)) {
        panel.send_to = (config.devices.size() > 1) ? config.devices[1].id : config.devices[0].id;
    }
    if (!has_device(config, panel.ping_from)) {
        panel.ping_from = config.devices.front().id;
    }
    if (panel.ping_to.empty()) {
        // The first other host that has an address.
        for (const DeviceConfig& device : config.devices) {
            if (device.id != panel.ping_from) {
                panel.ping_to = host_address_text(config, device.id);
            }
            if (!panel.ping_to.empty()) {
                break;
            }
        }
    }
}

void start(const design::Document& doc, std::optional<RunSession>& run, RunPanelState& panel,
           CanvasState& canvas, StatusMessage& status) {
    std::vector<Problem> problems;
    run = start_run(doc, problems);
    if (!run) {
        // Point at what is wrong: select the first device or link concerned.
        canvas.selection = first_error_item(problems);
        set_error(status, "Cannot run: the design has errors");
        panel.problems = std::move(problems);
        panel.show_problems = true;
        return;
    }
    // Whatever editing was half done is dropped: the design is frozen now.
    canvas.drag = Drag::None;
    canvas.cable_start.reset();
    panel.frames_seen = 0;
    panel.ping_text_seen = 0;
    choose_default_devices(run->simulation.config, panel);
    set_status(status, "Running. Ping from the Ping panel, then press Next frame to follow it.");
}

void draw_device_list(const char* id, const design::Document& doc, const NetworkConfig& config,
                      DeviceId& chosen) {
    ImGui::SetNextItemWidth(DeviceListWidth);
    if (!ImGui::BeginCombo(id, device_name(doc, chosen))) {
        return;
    }
    for (const DeviceConfig& device : config.devices) {
        const bool selected = (device.id == chosen);
        if (ImGui::Selectable(device.name.c_str(), selected)) {
            chosen = device.id;
        }
        if (selected) {
            ImGui::SetItemDefaultFocus();
        }
    }
    ImGui::EndCombo();
}

void draw_send_controls(const design::Document& doc, RunSession& run, RunPanelState& panel,
                        StatusMessage& status) {
    const NetworkConfig& config = run.simulation.config;
    if (config.devices.empty()) {
        ImGui::TextDisabled("Add hosts to the design to send frames.");
        return;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Send a test frame from");
    ImGui::SameLine();
    draw_device_list("##send_from", doc, config, panel.send_from);
    ImGui::SameLine();
    ImGui::TextUnformatted("to");
    ImGui::SameLine();
    draw_device_list("##send_to", doc, config, panel.send_to);
    ImGui::SameLine();
    if (ImGui::Button("Send")) {
        const SimTime now = current_time(run.simulation);
        if (const Result<void> sent = send_test_frame(run, panel.send_from, panel.send_to); !sent) {
            set_error(status, "Cannot send: " + sent.error().message);
        } else {
            set_status(status, std::string{"Test frame from "} + device_name(doc, panel.send_from) +
                                   " to " + device_name(doc, panel.send_to) + " at " +
                                   format_seconds(now) + " s");
        }
    }
}

void next_frame(RunSession& run, const design::Document& doc, StatusMessage& status) {
    switch (run_to_next_frame(run)) {
        case NextFrameOutcome::Reached: {
            const Transmission& frame = transmissions(run.simulation).back();
            set_status(status, "Paused at " + format_seconds(frame.start_time) + " s: frame " +
                                   std::to_string(frame.number) + " leaves " +
                                   device_name(doc, frame.sender));
            return;
        }
        case NextFrameOutcome::NoneComing:
            set_status(status, "No frame is coming: nothing will be sent until you ping or send "
                               "a test frame");
            return;
        case NextFrameOutcome::BudgetExceeded:
            set_error(status, "No frame within " + std::to_string(NextFrameEventBudget) +
                                  " events: the run stays where it was");
            return;
    }
}

// Grey text that wraps at the panel's edge, for what a panel shows while empty.
void hint_text(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// The window that lists why a Run was refused.
void draw_problems_popup(RunPanelState& panel) {
    if (panel.show_problems) {
        ImGui::OpenPopup(ProblemsPopup);
        panel.show_problems = false;
    }
    // ImGui's flags are plain int enums; this one needs no combining.
    if (!ImGui::BeginPopupModal(ProblemsPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::TextUnformatted("The design has errors. Fix them, then press Run again:");
    ImGui::Spacing();
    for (const Problem& problem : panel.problems) {
        const bool error = (problem.severity == Severity::Error);
        ImGui::TextColored(error ? ErrorColor : WarningColor, "%s", error ? "Error" : "Warning");
        ImGui::SameLine();
        ImGui::TextUnformatted(problem.message.c_str());
    }
    ImGui::Spacing();
    if (ImGui::Button("Close")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace

void draw_run_controls(const design::Document& doc, std::optional<RunSession>& run,
                       RunPanelState& panel, CanvasState& canvas, StatusMessage& status) {
    draw_problems_popup(panel);

    if (!run) {
        if (ImGui::Button("Run")) {
            start(doc, run, panel, canvas, status);
        }
        if (!run) {
            ImGui::SameLine();
            ImGui::TextDisabled("Run the network: frames, timing, everything on the wire.");
            return;
        }
    } else if (ImGui::Button("Stop")) {
        run.reset();
        set_status(status, "Stopped: back to editing. The design is as it was.");
        return;
    }

    RunSession& session = *run;
    ImGui::SameLine();
    if (ImGui::Button(session.paused ? "Play" : "Pause",
                      ImVec2{ImGui::GetFontSize() * 4.0f, 0.0f})) {
        session.paused = !session.paused;
    }
    ImGui::SameLine();
    if (ImGui::Button("Step")) {
        if (step_run(session)) {
            set_status(status,
                       "Stepped to " + format_seconds(current_time(session.simulation)) + " s");
        } else {
            set_status(status, "Paused: nothing left to do, no event is waiting");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Next frame")) {
        next_frame(session, doc, status);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Skip ahead to the moment the next frame is sent, and pause.");
    }

    // Speed: an index into the list of steps, so the slider moves on a
    // logarithmic scale (each notch about doubles the speed).
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Speed");
    ImGui::SameLine();
    const std::span<const SimTime> steps = speed_steps();
    int index = static_cast<int>(speed_step_index(session.speed));
    const std::string label = format_speed(session.speed);
    ImGui::SetNextItemWidth(SpeedSliderWidth);
    if (ImGui::SliderInt("##speed", &index, 0, static_cast<int>(steps.size()) - 1, label.c_str(),
                         ImGuiSliderFlags_NoInput)) {
        session.speed = steps[static_cast<std::size_t>(index)];
    }
    ImGui::SameLine();
    ImGui::Text("t = %s s", format_seconds(current_time(session.simulation)).c_str());
    if (session.paused) {
        ImGui::SameLine();
        ImGui::TextColored(WarningColor, "(paused)");
    }

    draw_send_controls(doc, session, panel, status);
}

void draw_frames_panel(const char* title, const design::Document& doc,
                       const std::optional<RunSession>& run, RunPanelState& panel) {
    if (!ImGui::Begin(title)) {
        ImGui::End();
        return;
    }
    if (!run) {
        hint_text("Press Run, then send a test frame: every frame sent appears here.");
        ImGui::End();
        return;
    }
    const std::span<const Transmission> record = transmissions(run->simulation);
    const SimTime now = current_time(run->simulation);

    // ImGui's flags are plain int enums, combined with |: that is its API.
    // NOLINTBEGIN(bugprone-signed-bitwise)
    const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_SizingStretchProp;
    // NOLINTEND(bugprone-signed-bitwise)
    if (!ImGui::BeginTable("frames", 6, flags)) {
        ImGui::End();
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1); // the header row stays visible
    ImGui::TableSetupColumn("No.");
    ImGui::TableSetupColumn("Time (s)");
    ImGui::TableSetupColumn("From");
    ImGui::TableSetupColumn("To");
    ImGui::TableSetupColumn("Length");
    ImGui::TableSetupColumn("Outcome");
    ImGui::TableHeadersRow();

    // Follow new frames only if the list was already at its end, so reading
    // older rows is not interrupted.
    const bool at_end = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();

    // The clipper hands out only the rows that are visible, so a run with a
    // million frames costs no more to show than one with ten.
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(record.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const Transmission& transmission = record[static_cast<std::size_t>(row)];
            const std::optional<DeviceId> to = receiver(run->simulation, transmission);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(std::to_string(transmission.number).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(format_seconds(transmission.start_time).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(device_name(doc, transmission.sender));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(to.has_value() ? device_name(doc, *to) : "-");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(std::to_string(transmission.frame.size()).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(outcome_text(transmission, now));
        }
    }
    if ((record.size() > panel.frames_seen) && at_end) {
        ImGui::SetScrollHereY(1.0f);
    }
    panel.frames_seen = record.size();

    ImGui::EndTable();
    ImGui::End();
}

void draw_ping_panel(const char* title, const design::Document& doc, std::optional<RunSession>& run,
                     RunPanelState& panel, StatusMessage& status) {
    if (!ImGui::Begin(title)) {
        ImGui::End();
        return;
    }
    if (!run) {
        hint_text("Press Run, then ping from one host to another: the replies appear "
                  "here, as in a terminal.");
        ImGui::End();
        return;
    }
    RunSession& session = *run;
    const NetworkConfig& config = session.simulation.config;
    if (config.devices.empty()) {
        ImGui::TextDisabled("Add hosts to the design to ping.");
        ImGui::End();
        return;
    }

    // From [PC-1 v] to [192.168.1.20] [Host v] [Ping]
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("From");
    ImGui::SameLine();
    draw_device_list("##ping_from", doc, config, panel.ping_from);
    ImGui::SameLine();
    ImGui::TextUnformatted("to");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(AddressFieldWidth);
    input_text("##ping_to", "address", panel.ping_to);
    ImGui::SameLine();
    // Picking a host fills in its address, as typing it would. Only the
    // arrow is shown, to keep the row short.
    if (ImGui::BeginCombo("##ping_pick", "", ImGuiComboFlags_NoPreview)) {
        for (const DeviceConfig& device : config.devices) {
            const std::string address = host_address_text(config, device.id);
            const std::string label = device.name + (address.empty() ? "  (no address)" : "");
            if (ImGui::Selectable(label.c_str(), false) && !address.empty()) {
                panel.ping_to = address;
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Ping a host: fills in its address");
    }
    ImGui::SameLine();
    if (ImGui::Button("Ping")) {
        if (const Result<void> started = start_ping(session, panel.ping_from, panel.ping_to);
            !started) {
            set_error(status, "Cannot ping: " + started.error().message);
        } else {
            set_status(status, std::string{"Ping from "} + device_name(doc, panel.ping_from) +
                                   " to " + panel.ping_to + " at " +
                                   format_seconds(current_time(session.simulation)) +
                                   " s. Press Next frame to follow it.");
        }
    }

    // The terminal: what ping printed on the chosen host, so far.
    const std::string text = ping_terminal(session, panel.ping_from);
    const ImGuiChildFlags child_flags = ImGuiChildFlags_Borders;
    if (ImGui::BeginChild("terminal", ImVec2{0.0f, 0.0f}, child_flags,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
        if (text.empty()) {
            ImGui::TextDisabled("%s has not pinged yet.", device_name(doc, panel.ping_from));
        } else {
            const bool at_end = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
            ImGui::TextUnformatted(text.c_str());
            // Follow new lines, as a terminal does, unless the user scrolled up.
            if (text.size() != panel.ping_text_seen && at_end) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        panel.ping_text_seen = text.size();
    }
    ImGui::EndChild();
    ImGui::End();
}

} // namespace netsim::designer
