# netsim::design: the design document and its edit operations (ADR-0010).
# Editor logic lives here so it can be tested without a window. For now it
# needs only the core; JSON reading and writing (#28) will add engine::data.
add_library(netsim_design STATIC)
add_library(netsim::design ALIAS netsim_design)

target_sources(netsim_design PRIVATE
    src/document.cpp
)

target_include_directories(netsim_design PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

target_link_libraries(netsim_design PUBLIC netsim::core)

netsim_set_project_options(netsim_design)
