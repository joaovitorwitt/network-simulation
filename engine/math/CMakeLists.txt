# engine::math: vectors, matrices, geometry. May depend only on core; never on
# platform or render (carcosa ADR-0004).

add_library(engine_math STATIC
    src/vec2.cpp
    src/vec3.cpp
)
add_library(engine::math ALIAS engine_math)

target_include_directories(engine_math PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

# PUBLIC: math headers use core types (f32), so anything that uses math also
# needs core's include folder and library.
target_link_libraries(engine_math PUBLIC engine::core)

netsim_set_project_options(engine_math)
