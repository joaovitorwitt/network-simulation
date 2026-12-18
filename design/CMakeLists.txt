# netsim::design: the design document and its edit operations (ADR-0010).
# Editor logic lives here so it can be tested without a window. It needs only
# the core, so it builds everywhere the core does, WebAssembly included.
add_library(netsim_design STATIC)
add_library(netsim::design ALIAS netsim_design)

target_sources(netsim_design PRIVATE
    src/document.cpp
    src/history.cpp
)

target_include_directories(netsim_design PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

target_link_libraries(netsim_design PUBLIC netsim::core)

netsim_set_project_options(netsim_design)

# netsim::design_json: design files, a Document as JSON and back (#28). A
# library of its own because it needs engine::data (yyjson): a build without
# NETSIM_BUILD_DATA, such as the WebAssembly one, still has netsim::design.
# Its header exposes only netsim types; the engine stays a private detail.
if(NETSIM_BUILD_DATA)
    add_library(netsim_design_json STATIC)
    add_library(netsim::design_json ALIAS netsim_design_json)

    target_sources(netsim_design_json PRIVATE
        src/document_json.cpp
    )

    target_link_libraries(netsim_design_json
        PUBLIC netsim::design
        PRIVATE engine::core engine::data
    )

    netsim_set_project_options(netsim_design_json)
endif()
