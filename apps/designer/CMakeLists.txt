# netsim-designer: the graphical design tool (ADR-0004, ADR-0011). Built only when
# NETSIM_BUILD_DEBUG_UI and NETSIM_BUILD_DATA are on: its whole interface is drawn
# with Dear ImGui, and designs are saved as JSON.

# designer_logic: the editor's pure parts (geometry, hit testing, runs, files), with no ImGui,
# so designer_tests can check them without a window.
add_library(designer_logic STATIC
    src/cable_tool.cpp
    src/canvas_view.cpp
    src/document_file.cpp
    src/edit_history.cpp
    src/frame_inspector.cpp
    src/live_tables.cpp
    src/packet_comparison.cpp
    src/properties.cpp
    src/queues.cpp
    src/run_session.cpp
)
target_include_directories(designer_logic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
# engine::render for Camera2D (pure math; no OpenGL call is made from here);
# netsim::design_json and engine::core to read and write design files.
target_link_libraries(designer_logic
    PUBLIC netsim::design engine::render
    PRIVATE netsim::design_json engine::core
)
netsim_set_project_options(designer_logic)

add_executable(netsim_designer
    src/app.cpp
    src/byte_marks.cpp
    src/canvas_panel.cpp
    src/edit_menu.cpp
    src/file_menu.cpp
    src/follow_view.cpp
    src/frames_panel.cpp
    src/help_menu.cpp
    src/properties_panel.cpp
    src/run_panel.cpp
    src/text_input.cpp
    src/main.cpp
)

# The binary is called "netsim-designer" (netsim-designer.exe on Windows).
set_target_properties(netsim_designer PROPERTIES OUTPUT_NAME netsim-designer)

# engine::debug_ui brings engine::platform (SDL3), engine::render (OpenGL) and ImGui.
target_link_libraries(netsim_designer PRIVATE designer_logic netsim::core engine::debug_ui)
netsim_set_project_options(netsim_designer)

# The fonts in assets/, and the licenses of what the program ships with.
netsim_copy_assets(netsim_designer)
netsim_copy_notices(netsim_designer)
netsim_copy_examples(netsim_designer)
netsim_copy_guide(netsim_designer)
