cmake_minimum_required(VERSION 3.31)

project(
    netsim
    VERSION 0.1.0
    DESCRIPTION "Computer network design and learning tool with a deterministic simulator"
    LANGUAGES CXX)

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
option(NETSIM_BUILD_APPS "Build the applications under apps/" ${PROJECT_IS_TOP_LEVEL})
option(NETSIM_ENABLE_SANITIZERS "Build with AddressSanitizer/UBSan where supported" OFF)
option(NETSIM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (used in CI)" OFF)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Sanitizers)

# Sanitizers must be applied to *every* translation unit, including third-party
# ones, so this runs before any target or dependency is defined.
if(NETSIM_ENABLE_SANITIZERS)
    netsim_enable_sanitizers()
endif()

# --- Targets -----------------------------------------------------------------
add_subdirectory(core)

if(NETSIM_BUILD_APPS)
    add_subdirectory(apps/cli)
endif()

if(NETSIM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
