cmake_minimum_required(VERSION 3.31)

project(
    netsim
    VERSION 0.1.0
    DESCRIPTION "Computer network design and learning tool with a deterministic simulator"
    # Our code is C++. C is enabled for third-party code written in C (SDL3,
    # yyjson, glad, stb).
    LANGUAGES C CXX)

# --- Language standard -------------------------------------------------------
# Every target also requests cxx_std_20 explicitly; these globals make sure
# third-party code fetched below is compiled the same way.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF) # -std=c++20, not -std=gnu++20

# We don't use C++20 modules (yet). Turning off the module scan makes builds
# faster and keeps compile_commands.json free of flags clangd can't parse.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# compile_commands.json for clangd (also set by the presets).
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Put every executable (and DLL) in one folder, so the CLI, the tests and any
# runtime DLLs (e.g. the MSVC AddressSanitizer runtime) sit side by side.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")

# Our code is built without C++ exceptions (ADR-0006). With MSVC-style
# compilers CMake turns them on (/EHsc) for every target; remove that default
# here, before any target exists, so each target decides for itself through
# netsim_disable_exceptions() / netsim_enable_exceptions().
if(MSVC)
    string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

# --- Options -----------------------------------------------------------------
option(NETSIM_BUILD_TESTS "Build the Catch2 test suite" ${PROJECT_IS_TOP_LEVEL})
option(NETSIM_BUILD_ENGINE_TESTS "Build engine_tests too (needs NETSIM_BUILD_TESTS)" ON)
option(NETSIM_BUILD_APPS "Build the applications under apps/" ${PROJECT_IS_TOP_LEVEL})
option(NETSIM_ENABLE_SANITIZERS "Build with AddressSanitizer/UBSan where supported" OFF)
option(NETSIM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (used in CI)" OFF)
option(NETSIM_FORCE_ASSERTS "Keep NETSIM_ASSERT and NETSIM_CORE_ASSERT enabled in Release builds too" OFF)
# The tshark tests are skipped when tshark is missing; CI sets this so they cannot be.
option(NETSIM_REQUIRE_TSHARK "Fail to configure when tshark (Wireshark) is not found" OFF)
# Release archives (tools/package-release.cmake) must run on a computer without Visual Studio:
# link the MSVC runtime into the program instead of needing vcruntime140.dll next to it.
option(NETSIM_STATIC_RUNTIME "Link the MSVC C++ runtime statically (MSVC only)" OFF)
if(MSVC AND NETSIM_STATIC_RUNTIME)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Engine modules (engine/, copied from carcosa v0.1.0; see ADR-0005). The
# simulation core needs none of them; turning them off skips the SDL3, Dear
# ImGui and yyjson downloads. Apps may use them: the CLI needs engine::data (it
# reads design files, which are JSON), the editor all of them.
option(NETSIM_BUILD_PLATFORM "Build engine::platform (downloads SDL3)" ON)
option(NETSIM_BUILD_RENDER "Build engine::render (OpenGL 3.3)" ON)
option(NETSIM_BUILD_DEBUG_UI "Build engine::debug_ui (downloads Dear ImGui)" ON)
option(NETSIM_BUILD_DATA "Build engine::data: JSON and PNG files (downloads yyjson)" ON)

# Rendering draws into a platform window; the debug UI is drawn by render.
if(NETSIM_BUILD_RENDER AND NOT NETSIM_BUILD_PLATFORM)
    message(FATAL_ERROR "NETSIM_BUILD_RENDER requires NETSIM_BUILD_PLATFORM=ON")
endif()
if(NETSIM_BUILD_DEBUG_UI AND NOT NETSIM_BUILD_RENDER)
    message(FATAL_ERROR "NETSIM_BUILD_DEBUG_UI requires NETSIM_BUILD_RENDER=ON")
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CompilerWarnings) # netsim_set_project_options(), netsim_set_test_options()
include(Sanitizers)       # netsim_enable_sanitizers()
include(Dependencies)     # pinned third-party downloads
include(Assets)           # netsim_copy_assets(), netsim_copy_notices()

# Sanitizers must be applied to *every* translation unit, including third-party
# ones, so this runs before any target or dependency is defined.
if(NETSIM_ENABLE_SANITIZERS)
    netsim_enable_sanitizers()
endif()

# --- Targets -----------------------------------------------------------------
add_subdirectory(core)
add_subdirectory(design)

# Third-party code kept in this repository, as opposed to the downloads
# declared in cmake/Dependencies.cmake.
if(NETSIM_BUILD_RENDER)
    add_subdirectory(third_party/glad)
endif()
add_subdirectory(third_party/stb) # stb_truetype (render) and stb_image (data)

add_subdirectory(engine)

if(NETSIM_BUILD_APPS)
    # The CLI reads design files, which are JSON.
    if(NETSIM_BUILD_DATA)
        add_subdirectory(apps/cli)
    endif()
    # The editor draws its whole interface with Dear ImGui and saves designs as JSON.
    if(NETSIM_BUILD_DEBUG_UI AND NETSIM_BUILD_DATA)
        add_subdirectory(apps/designer)
    endif()
endif()

if(NETSIM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
