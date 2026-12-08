# engine::debug_ui: developer tools drawn with Dear ImGui (carcosa ADR-0013).
# Depends on core, platform and render.

# --- Dear ImGui (third-party) ------------------------------------------------
# ImGui has no CMake build, so FetchContent_MakeAvailable only downloads it
# (declared in cmake/Dependencies.cmake), and the target is defined here:
# ImGui's core files, the official SDL3 backend, and the OpenGL 3 backend
# compiled with glad through third_party/imgui/imgui_impl_opengl3_glad.cpp.
FetchContent_MakeAvailable(imgui)

add_library(engine_imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_demo.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
    "${PROJECT_SOURCE_DIR}/third_party/imgui/imgui_impl_opengl3_glad.cpp"
)
add_library(engine::imgui ALIAS engine_imgui)

# SYSTEM: warnings inside ImGui's headers are not reported in our code.
target_include_directories(engine_imgui SYSTEM PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)
target_link_libraries(engine_imgui PRIVATE SDL3::SDL3 engine::glad)
# ImGui does not use exceptions; build it like engine code, so the standard
# library is configured the same way everywhere (_HAS_EXCEPTIONS=0 on MSVC).
target_compile_features(engine_imgui PUBLIC cxx_std_20)
netsim_disable_exceptions(engine_imgui)

# --- engine::debug_ui ---------------------------------------------------------
add_library(engine_debug_ui STATIC
    src/debug_ui.cpp
)
add_library(engine::debug_ui ALIAS engine_debug_ui)

target_include_directories(engine_debug_ui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(engine_debug_ui
    # PUBLIC engine::imgui: applications call ImGui functions directly (carcosa ADR-0013).
    PUBLIC engine::core engine::platform engine::render engine::imgui
)

netsim_set_project_options(engine_debug_ui)
