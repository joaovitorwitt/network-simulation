# engine::platform: windows, events and input, through SDL3 (carcosa ADR-0010).
# Depends on core. The only module allowed to talk to the operating system
# (carcosa ADR-0004).

# SDL3 build options. They must be set before FetchContent_MakeAvailable;
# SDL's option() calls then use these values instead of its defaults.
set(SDL_SHARED OFF)        # no SDL3.dll / libSDL3.so to ship next to the program
set(SDL_STATIC ON)         # link SDL into the program instead
set(SDL_TEST_LIBRARY OFF)  # SDL's own test helpers, not needed
set(SDL_EXAMPLES OFF)      # SDL's own examples, not needed

# Download (first time only) and build SDL3, declared in
# cmake/Dependencies.cmake. SDL is written in C.
FetchContent_MakeAvailable(SDL3)

add_library(engine_platform STATIC
    src/file_dialog.cpp
    src/input.cpp
    src/paths.cpp
    src/platform.cpp
    src/window.cpp
)
add_library(engine::platform ALIAS engine_platform)

target_include_directories(engine_platform PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(engine_platform
    # PUBLIC: platform headers use core types (Result).
    PUBLIC engine::core
    # PRIVATE: only platform's .cpp files include SDL headers, so code using
    # engine::platform does not get SDL's include folder. (For a static
    # library, CMake still links SDL into the final program, because the
    # library's code needs it.)
    PRIVATE SDL3::SDL3
)

netsim_set_project_options(engine_platform)
