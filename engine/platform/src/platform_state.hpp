#pragma once

// PRIVATE to the platform module (it lives in src/, not include/): the
// definition of PlatformState, shared by the platform's .cpp files. Code
// outside the module only sees the forward declaration in platform.hpp.

#include <memory>
#include <mutex>
#include <vector>

#include "engine/platform/file_dialog.hpp"
#include "engine/platform/sdl_access.hpp"

namespace engine::platform::detail {

// The answers of file dialogs, waiting for take_file_dialog_results(). SDL may
// call the dialog's callback on another thread, so every access holds the
// mutex.
struct FileDialogQueue {
    std::mutex mutex;
    std::vector<FileDialogResult> results;
};

// Everything the platform needs to remember between calls.
struct PlatformState {
    bool headless = false;

    // Engine modules that want raw SDL events (carcosa ADR-0013); see sdl_access.hpp.
    SdlEventHook event_hook = nullptr;
    void* event_hook_user_data = nullptr;

    // Shared with every dialog still open, so a dialog that answers after the
    // Platform is gone still writes to a live queue (nobody reads it then).
    std::shared_ptr<FileDialogQueue> file_dialogs = std::make_shared<FileDialogQueue>();
};

} // namespace engine::platform::detail
