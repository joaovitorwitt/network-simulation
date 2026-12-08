#include "engine/platform/paths.hpp"

#include <SDL3/SDL.h>

#include <format>
#include <string>
#include <string_view>

#include "engine/core/log.hpp"
#include "engine/core/result.hpp"

namespace engine::platform {

std::string executable_directory() {
    // SDL asks the operating system once and keeps the answer; the string
    // belongs to SDL and must not be freed.
    const char* base = SDL_GetBasePath();
    if (base == nullptr) {
        // Rare (very unusual systems). The working directory is the best guess.
        core::log_warning("could not find the executable's folder: {}", SDL_GetError());
        return "./";
    }
    return base;
}

std::string asset_path(std::string_view relative_path) {
    std::string path = executable_directory();
    path += "assets/";
    path += relative_path;
    return path;
}

core::Result<std::string> user_data_directory(std::string_view organization,
                                              std::string_view application) {
    // SDL wants zero-terminated C strings; a string_view may not be terminated.
    const std::string organization_c{organization};
    const std::string application_c{application};
    // SDL_GetPrefPath creates the folder if needed and returns a string that we
    // own and must release with SDL_free.
    char* path = SDL_GetPrefPath(organization_c.c_str(), application_c.c_str());
    if (path == nullptr) {
        return core::Error{
            std::format("could not find or create the user data folder: {}", SDL_GetError()),
        };
    }
    std::string result{path};
    SDL_free(path);
    return result;
}

} // namespace engine::platform
