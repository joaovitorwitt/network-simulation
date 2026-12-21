# Builds the release archive for the current platform: a zip on Windows, a tar.gz on Linux.
#
# Usage (from the repository root; on Windows from a Developer PowerShell for VS):
#   cmake -P tools/package-release.cmake
#   cmake -DVERSION=0.1.0 -P tools/package-release.cmake
#
# It configures and builds the `release` preset (with the MSVC runtime linked statically, so
# the program runs on a computer without Visual Studio), copies what a user needs into
# build/release/package/netsim-<version>-<os>-x64/ and archives that folder next to it.
# VERSION defaults to the project version in CMakeLists.txt. The archive's path is printed
# as the last line, and in the GITHUB_OUTPUT file when CI runs this.

cmake_minimum_required(VERSION 3.31)

get_filename_component(repo_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

if(NOT VERSION)
    file(READ "${repo_root}/CMakeLists.txt" top_level)
    string(REGEX MATCH "VERSION ([0-9]+\\.[0-9]+\\.[0-9]+)" _ "${top_level}")
    set(VERSION "${CMAKE_MATCH_1}")
endif()
if(NOT VERSION)
    message(FATAL_ERROR "Pass the version with -DVERSION=<x.y.z>")
endif()

if(CMAKE_HOST_WIN32)
    set(os_name windows)
    set(exe_suffix ".exe")
else()
    set(os_name linux)
    set(exe_suffix "")
endif()

set(build_dir "${repo_root}/build/release")
set(package_name "netsim-${VERSION}-${os_name}-x64")
set(stage_root "${build_dir}/package")
set(stage "${stage_root}/${package_name}")

# --- Build ----------------------------------------------------------------------------
foreach(step
    "--preset;release;-DNETSIM_STATIC_RUNTIME=ON"
    "--build;--preset;release;--target;netsim_cli;netsim_designer")
    execute_process(COMMAND "${CMAKE_COMMAND}" ${step}
        WORKING_DIRECTORY "${repo_root}" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "cmake ${step} failed (${result})")
    endif()
endforeach()

# --- Stage ----------------------------------------------------------------------------
file(REMOVE_RECURSE "${stage}")
file(MAKE_DIRECTORY "${stage}")
foreach(program netsim-designer netsim)
    set(binary "${build_dir}/bin/${program}${exe_suffix}")
    if(NOT EXISTS "${binary}")
        message(FATAL_ERROR "Missing ${binary}")
    endif()
    file(COPY "${binary}" DESTINATION "${stage}")
endforeach()
file(COPY "${repo_root}/assets" DESTINATION "${stage}")
file(COPY "${repo_root}/examples" DESTINATION "${stage}")
file(COPY "${repo_root}/docs/guide.md" DESTINATION "${stage}/docs")
file(COPY "${repo_root}/THIRD_PARTY_NOTICES.txt" DESTINATION "${stage}")

# README.txt: the template has @VERSION@ and one platform section.
file(READ "${repo_root}/tools/release-readme-${os_name}.txt" platform_notes)
file(READ "${repo_root}/tools/release-readme.txt" readme)
string(REPLACE "@PLATFORM_NOTES@" "${platform_notes}" readme "${readme}")
string(REPLACE "@VERSION@" "${VERSION}" readme "${readme}")
file(WRITE "${stage}/README.txt" "${readme}")

# --- Archive --------------------------------------------------------------------------
if(os_name STREQUAL "windows")
    set(archive "${stage_root}/${package_name}.zip")
    set(format --format=zip)
else()
    set(archive "${stage_root}/${package_name}.tar.gz")
    set(format --format=gnutar)
    set(compress z)
endif()
file(REMOVE "${archive}")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar c${compress}f "${archive}" ${format} "${package_name}"
    WORKING_DIRECTORY "${stage_root}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not create ${archive} (${result})")
endif()

if(DEFINED ENV{GITHUB_OUTPUT})
    file(APPEND "$ENV{GITHUB_OUTPUT}" "archive=${archive}\n")
endif()
message(STATUS "Archive: ${archive}")
