#include "help_menu.hpp"

#include <engine/platform/paths.hpp>

#include <imgui.h>

#include <string>

#include "app.hpp"

namespace netsim::designer {

namespace {

// The guide as GitHub shows it: formatted, and always the newest text.
constexpr const char* OnlineGuideUrl =
    "https://github.com/joaovitorwitt/network-simulation/blob/main/docs/guide.md";

// Where feedback goes: the page that offers the issue forms and a link to the discussions.
constexpr const char* FeedbackUrl =
    "https://github.com/joaovitorwitt/network-simulation/issues/new/choose";

void open_or_report(App& app, const std::string& url, const std::string& what) {
    if (engine::platform::open_url(url)) {
        app.status = StatusMessage{.text = "Opened " + what, .is_error = false};
    } else {
        app.status = StatusMessage{.text = "Could not open " + what + ": " + url, .is_error = true};
    }
}

} // namespace

void draw_help_menu_items(App& app) {
    if (ImGui::MenuItem("User guide")) {
        // The copy next to the program: it matches this version and needs no network.
        const std::string path = engine::platform::executable_directory() + "docs/guide.md";
        open_or_report(app, engine::platform::file_url(path), "docs/guide.md");
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Opens docs/guide.md, next to the program, in your text editor.");
    }
    if (ImGui::MenuItem("User guide on the web")) {
        open_or_report(app, OnlineGuideUrl, "the user guide in the browser");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Send feedback")) {
        open_or_report(app, FeedbackUrl, "the feedback page in the browser");
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Opens the project's page on GitHub in your browser: report a problem,\n"
            "say where you got stuck, or ask a question. Needs a free GitHub account.\n"
            "The program itself sends nothing.");
    }
}

} // namespace netsim::designer
