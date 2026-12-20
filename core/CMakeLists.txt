add_library(netsim_core STATIC)
add_library(netsim::core ALIAS netsim_core) # consumers link to netsim::core

target_sources(netsim_core PRIVATE
    src/arp.cpp
    src/assert.cpp
    src/bytes.cpp
    src/checksum.cpp
    src/dissect.cpp
    src/ethernet.cpp
    src/host.cpp
    src/icmp.cpp
    src/ipv4.cpp
    src/ipv4_address.cpp
    src/mac_address.cpp
    src/network_config.cpp
    src/packet_trace.cpp
    src/pcap.cpp
    src/ping.cpp
    src/ping_text.cpp
    src/router.cpp
    src/sim_time.cpp
    src/simulation.cpp
    src/switch.cpp
    src/version.cpp
)

# Generate a private header with the version numbers from project(VERSION ...),
# so the version is defined in exactly one place (the root CMakeLists.txt).
configure_file(src/version_config.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version_config.hpp"
               @ONLY)

target_include_directories(
    netsim_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"      # <netsim/...> for consumers
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")   # implementation-only headers

# Assertions normally follow NDEBUG (off in Release). NETSIM_FORCE_ASSERTS
# keeps them on. PUBLIC: NETSIM_CORE_ASSERT is expanded in the code that uses
# it, so every target that links netsim_core must see the same setting.
if(NETSIM_FORCE_ASSERTS)
    target_compile_definitions(netsim_core PUBLIC NETSIM_CORE_ASSERTS_ENABLED=1)
endif()

netsim_set_project_options(netsim_core)
