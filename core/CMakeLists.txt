add_library(netsim_core STATIC)
add_library(netsim::core ALIAS netsim_core) # consumers link to netsim::core

target_sources(netsim_core PRIVATE src/version.cpp)

# Generate a private header with the version numbers from project(VERSION ...),
# so the version is defined in exactly one place (the root CMakeLists.txt).
configure_file(src/version_config.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version_config.hpp"
               @ONLY)

target_include_directories(
    netsim_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"      # <netsim/...> for consumers
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")   # implementation-only headers

target_compile_features(netsim_core PUBLIC cxx_std_20)
netsim_set_project_options(netsim_core)
