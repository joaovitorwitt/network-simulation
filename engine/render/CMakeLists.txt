# engine::render: drawing with OpenGL 3.3 core (carcosa ADR-0003, carcosa ADR-0011).
# Depends on core, math and platform.

add_library(engine_render STATIC
    src/buffer.cpp
    src/camera_2d.cpp
    src/context.cpp
    src/draw.cpp
    src/font.cpp
    src/gl_handle.cpp
    src/quad_list.cpp
    src/renderer_2d.cpp
    src/shader.cpp
    src/texture.cpp
)
add_library(engine::render ALIAS engine_render)

target_include_directories(engine_render PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(engine_render
    # PUBLIC: render headers use types from these modules (Vec4, Window, Result).
    PUBLIC engine::core engine::math engine::platform
    # PRIVATE: only render's .cpp files call OpenGL and SDL directly. Application code
    # draws through render's functions (carcosa ADR-0011).
    PRIVATE engine::glad engine::stb_truetype SDL3::SDL3
)

netsim_set_project_options(engine_render)
