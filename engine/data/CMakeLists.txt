# engine::data: loading and saving data files: JSON and PNG files (carcosa ADR-0014).
# Depends only on core. Uses yyjson (downloaded) and stb_image (vendored in
# third_party/stb).

# --- yyjson (third-party) -----------------------------------------------------
# Options are plain variables set before FetchContent_MakeAvailable; yyjson's
# option() calls respect them (CMake policy CMP0077).
# The file API is disabled: every file goes through engine::core, which handles
# UTF-8 paths on Windows. Installing is for system packages, not for us.
set(YYJSON_DISABLE_FILE ON)
set(YYJSON_INSTALL OFF)
FetchContent_MakeAvailable(yyjson)

# --- engine::data -------------------------------------------------------------
add_library(engine_data STATIC
    src/image.cpp
    src/json.cpp
)
add_library(engine::data ALIAS engine_data)

target_include_directories(engine_data PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(engine_data
    PUBLIC engine::core
    # PUBLIC: json.hpp exposes yyjson handles, and an application may include <yyjson.h>
    # for what the engine layer lacks (carcosa ADR-0014).
    PUBLIC yyjson
    # PRIVATE: stb_image is an implementation detail of image.cpp.
    PRIVATE engine::stb_image
)

netsim_set_project_options(engine_data)
