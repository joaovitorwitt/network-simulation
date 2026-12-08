#pragma once

// Where the program's files are. See carcosa ADR-0012.
//
// Assets (fonts, later images and data) are copied into an `assets` folder next
// to each executable at build time (netsim_copy_assets in CMake). Finding them
// through the executable's own folder works whatever folder the program was
// started from (a terminal, VS Code, a file manager).
//
// Files the program writes (documents, settings) go to the per-user data folder
// instead (carcosa ADR-0014): the program's own folder may be read-only, for example
// under C:\Program Files, and is shared by every user of the computer.

#include <string>
#include <string_view>

#include "engine/core/result.hpp"

namespace engine::platform {

// The folder that contains the running executable, as UTF-8, ending with a path
// separator. Does not need init_platform().
[[nodiscard]] std::string executable_directory();

// The full path of a file in the assets folder next to the executable, for
// example asset_path("fonts/ui.ttf"). Use forward slashes; they work on every
// platform.
[[nodiscard]] std::string asset_path(std::string_view relative_path);

// The folder for this user's data of this program (settings, autosaves), as UTF-8,
// ending with a path separator; created if it does not exist. For example,
// user_data_directory("netsim", "network-simulation") on Windows is
// C:\Users\<name>\AppData\Roaming\netsim\network-simulation\.
// Choose the names once and never change them, or users lose their settings.
// Does not need init_platform().
[[nodiscard]] core::Result<std::string> user_data_directory(std::string_view organization,
                                                            std::string_view application);

} // namespace engine::platform
