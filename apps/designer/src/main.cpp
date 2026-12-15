// netsim-designer: the graphical tool for designing networks (ADR-0004).
//
//     netsim-designer               opens the editor window
//     netsim-designer --smoke-test  starts the platform without a screen, prints
//                                   the version and exits (run by CTest in CI)

#include <engine/core/log.hpp>
#include <engine/core/result.hpp>
#include <engine/debug_ui/debug_ui.hpp>
#include <engine/platform/paths.hpp>
#include <engine/platform/platform.hpp>
#include <engine/platform/window.hpp>
#include <engine/render/context.hpp>
#include <netsim/version.hpp>

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>

#include "app.hpp"

namespace {

constexpr float UiFontSize = 18.0f;
// The byte view of the Frames panel: 74 characters a line must fit beside the
// field tree.
constexpr float MonospaceFontSize = 16.0f;

// Proves that the program links and that SDL starts, on machines without a
// screen or a GPU (CI). No window and no OpenGL.
int run_smoke_test() {
    const engine::core::Result<engine::platform::Platform> platform =
        engine::platform::init_platform({.headless = true});
    if (!platform) {
        engine::core::log_error("{}", platform.error().message);
        return EXIT_FAILURE;
    }
    std::cout << "netsim-designer " << netsim::version_string() << '\n';
    return EXIT_SUCCESS;
}

int run_editor() {
    // Created in this order, each needing the ones before it. Local variables
    // are destroyed in the reverse order of their declaration, so the UI goes
    // first and the platform last, as the engine requires.
    engine::core::Result<engine::platform::Platform> platform = engine::platform::init_platform({});
    if (!platform) {
        engine::core::log_error("{}", platform.error().message);
        return EXIT_FAILURE;
    }

    engine::core::Result<engine::platform::Window> window = engine::platform::create_window(
        platform.value(),
        {.title = "netsim designer", .width = 1280, .height = 800, .opengl = true});
    if (!window) {
        engine::core::log_error("{}", window.error().message);
        return EXIT_FAILURE;
    }

    engine::core::Result<engine::render::Context> context =
        engine::render::create_context(window.value(), {});
    if (!context) {
        engine::core::log_error("{}", context.error().message);
        return EXIT_FAILURE;
    }

    engine::core::Result<engine::debug_ui::DebugUi> ui = engine::debug_ui::init_debug_ui(
        platform.value(), window.value(), context.value(),
        {
            .font_path = engine::platform::asset_path("fonts/AtkinsonHyperlegible-Regular.ttf"),
            .font_size = UiFontSize,
            .monospace_font_path = engine::platform::asset_path("fonts/JetBrainsMono-Regular.ttf"),
            .monospace_font_size = MonospaceFontSize,
            .docking = true,
        });
    if (!ui) {
        engine::core::log_error("{}", ui.error().message);
        return EXIT_FAILURE;
    }

    netsim::designer::App app{
        .platform = &platform.value(),
        .window = &window.value(),
        .context = &context.value(),
        .ui = &ui.value(),
    };
    while (app.running) {
        netsim::designer::run_frame(app);
    }
    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char*> args{argv, static_cast<std::size_t>(argc)};
    if (args.size() == 1) {
        return run_editor();
    }
    if ((args.size() == 2) && (std::string_view{args[1]} == "--smoke-test")) {
        return run_smoke_test();
    }
    std::cerr << "usage: netsim-designer [--smoke-test]\n";
    return EXIT_FAILURE;
}
