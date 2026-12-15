#include "engine/platform/file_dialog.hpp"

#include <SDL3/SDL.h>

#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/assert.hpp"
#include "engine/core/types.hpp"
#include "engine/platform/platform.hpp"
#include "engine/platform/window.hpp"
#include "platform_state.hpp"

namespace engine::platform {

namespace {

// Everything one open dialog needs until its callback runs. SDL keeps only a
// pointer to the filters, so their text must live here, not in the caller's
// variables, which may be gone by then.
struct PendingDialog {
    std::shared_ptr<detail::FileDialogQueue> queue;
    u32 request = 0;
    std::vector<std::string> filter_names;
    std::vector<std::string> filter_patterns;
    std::vector<SDL_DialogFileFilter> filters;
    std::string default_location;
};

// Called by SDL once per dialog, maybe on another thread. filelist is null on
// error, empty (its first entry null) when the user cancelled, and otherwise
// lists the chosen files.
void SDLCALL on_dialog_closed(void* user_data, const char* const* filelist, int /*filter*/) {
    // Take back the ownership given to SDL in show_dialog(): the request is
    // freed when this function returns.
    const std::unique_ptr<PendingDialog> pending{static_cast<PendingDialog*>(user_data)};

    FileDialogResult result{};
    result.request = pending->request;
    if (filelist == nullptr) {
        result.outcome = FileDialogOutcome::Failed;
        result.error = std::string{"could not show the file dialog: "} + SDL_GetError();
    } else if (filelist[0] == nullptr) {
        result.outcome = FileDialogOutcome::Cancelled;
    } else {
        result.outcome = FileDialogOutcome::Chosen;
        result.path = filelist[0];
    }

    // The lock is released when `lock` goes out of scope, even on early return.
    const std::scoped_lock lock{pending->queue->mutex};
    pending->queue->results.push_back(std::move(result));
}

enum class DialogKind : u8 { Open, Save };

void show_dialog(DialogKind kind, Platform& platform, const Window* window,
                 std::span<const FileFilter> filters, std::string_view default_location,
                 u32 request) {
    NETSIM_ASSERT(platform.state != nullptr, "file dialogs need an initialized Platform");

    auto pending = std::make_unique<PendingDialog>();
    pending->queue = platform.state->file_dialogs;
    pending->request = request;
    pending->default_location = default_location;
    // Two passes: the strings must stop moving (vector growth moves them)
    // before SDL's filters point into them.
    for (const FileFilter& filter : filters) {
        pending->filter_names.emplace_back(filter.name);
        pending->filter_patterns.emplace_back(filter.pattern);
    }
    for (std::size_t i = 0; i < filters.size(); ++i) {
        pending->filters.push_back(SDL_DialogFileFilter{
            .name = pending->filter_names[i].c_str(),
            .pattern = pending->filter_patterns[i].c_str(),
        });
    }

    SDL_Window* const parent = (window != nullptr) ? window->handle.get() : nullptr;
    const SDL_DialogFileFilter* const filter_list =
        pending->filters.empty() ? nullptr : pending->filters.data();
    const int filter_count = static_cast<int>(pending->filters.size());
    const char* const location =
        pending->default_location.empty() ? nullptr : pending->default_location.c_str();

    // From here on SDL owns the request: on_dialog_closed() frees it. SDL
    // always calls the callback, also when it cannot show a dialog.
    PendingDialog* const user_data = pending.release();
    if (kind == DialogKind::Open) {
        SDL_ShowOpenFileDialog(on_dialog_closed, user_data, parent, filter_list, filter_count,
                               location, false);
    } else {
        SDL_ShowSaveFileDialog(on_dialog_closed, user_data, parent, filter_list, filter_count,
                               location);
    }
}

} // namespace

void show_open_file_dialog(Platform& platform, const Window* window,
                           std::span<const FileFilter> filters, std::string_view default_location,
                           u32 request) {
    show_dialog(DialogKind::Open, platform, window, filters, default_location, request);
}

void show_save_file_dialog(Platform& platform, const Window* window,
                           std::span<const FileFilter> filters, std::string_view default_location,
                           u32 request) {
    show_dialog(DialogKind::Save, platform, window, filters, default_location, request);
}

std::vector<FileDialogResult> take_file_dialog_results(Platform& platform) {
    NETSIM_ASSERT(platform.state != nullptr, "file dialogs need an initialized Platform");
    detail::FileDialogQueue& queue = *platform.state->file_dialogs;
    const std::scoped_lock lock{queue.mutex};
    // Swapping with an empty vector takes every result and leaves the queue
    // empty, while the lock is held.
    std::vector<FileDialogResult> results;
    results.swap(queue.results);
    return results;
}

} // namespace engine::platform
