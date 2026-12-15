# netsim-designer: the graphical design tool (ADR-0004, ADR-0011). Built only when
# NETSIM_BUILD_DEBUG_UI is on: its whole interface is drawn with Dear ImGui.

# designer_logic: the editor's pure parts (geometry, hit testing, runs), with no ImGui,
# so designer_tests can check them without a window.
add_library(designer_logic STATIC
    src/canvas_view.cpp
    src/frame_inspector.cpp
    src/properties.cpp
    src/run_session.cpp
)
target_include_directories(designer_logic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
# engine::render for Camera2D (pure math; no OpenGL call is made from here).
target_link_libraries(designer_logic PUBLIC netsim::design engine::render)
netsim_set_project_options(designer_logic)

add_executable(netsim_designer
    src/app.cpp
    src/canvas_panel.cpp
    src/frames_panel.cpp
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
