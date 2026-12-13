# netsim-designer: the graphical design tool (ADR-0004, ADR-0011). Built only when
# NETSIM_BUILD_DEBUG_UI is on: its whole interface is drawn with Dear ImGui.

add_executable(netsim_designer
    src/app.cpp
    src/main.cpp
)

# The binary is called "netsim-designer" (netsim-designer.exe on Windows).
set_target_properties(netsim_designer PROPERTIES OUTPUT_NAME netsim-designer)

# engine::debug_ui brings engine::platform (SDL3), engine::render (OpenGL) and ImGui.
target_link_libraries(netsim_designer PRIVATE netsim::core engine::debug_ui)
netsim_set_project_options(netsim_designer)

# The fonts in assets/, and the licenses of what the program ships with.
netsim_copy_assets(netsim_designer)
netsim_copy_notices(netsim_designer)
