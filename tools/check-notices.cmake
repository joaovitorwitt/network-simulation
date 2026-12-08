# Checks that THIRD_PARTY_NOTICES.txt has an entry for every third-party
# component this repository uses (docs/decisions/0005), so adding a dependency
# without its license text fails CI.
#
# Usage (from the repository root):
#   cmake -P tools/check-notices.cmake
#
# Each entry in the notices file carries a marker line "[id: <name>]". This
# script collects the names that must have one:
#   - every FetchContent_Declare(<name> ...) in cmake/Dependencies.cmake
#   - every folder in third_party/
#   - every font file (.ttf, .otf) in assets/fonts/
# It cannot tell whether a license text is complete or correct; that is still
# a person's job when adding a dependency.

cmake_minimum_required(VERSION 3.31)

get_filename_component(repo_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(READ "${repo_root}/THIRD_PARTY_NOTICES.txt" notices)

set(required_ids "")

# Downloaded dependencies.
file(READ "${repo_root}/cmake/Dependencies.cmake" dependencies)
string(REGEX MATCHALL "FetchContent_Declare\\([A-Za-z0-9_]+" declarations "${dependencies}")
foreach(declaration IN LISTS declarations)
    string(REPLACE "FetchContent_Declare(" "" name "${declaration}")
    list(APPEND required_ids "${name}")
endforeach()

# Code kept in the repository.
file(GLOB third_party_dirs LIST_DIRECTORIES true RELATIVE "${repo_root}/third_party"
    "${repo_root}/third_party/*")
foreach(dir IN LISTS third_party_dirs)
    if(IS_DIRECTORY "${repo_root}/third_party/${dir}")
        list(APPEND required_ids "${dir}")
    endif()
endforeach()

# Fonts shipped as assets.
file(GLOB fonts RELATIVE "${repo_root}/assets/fonts"
    "${repo_root}/assets/fonts/*.ttf" "${repo_root}/assets/fonts/*.otf")
list(APPEND required_ids ${fonts})

set(missing "")
foreach(id IN LISTS required_ids)
    string(FIND "${notices}" "[id: ${id}]" position)
    if(position EQUAL -1)
        list(APPEND missing "${id}")
    endif()
endforeach()

list(LENGTH required_ids checked)
if(missing)
    list(JOIN missing ", " missing_text)
    message(FATAL_ERROR
        "THIRD_PARTY_NOTICES.txt has no entry for: ${missing_text}.\n"
        "Add each one's license text with a line \"[id: <name>]\" (docs/decisions/0005).")
endif()
message(STATUS "THIRD_PARTY_NOTICES.txt covers all ${checked} third-party components.")
