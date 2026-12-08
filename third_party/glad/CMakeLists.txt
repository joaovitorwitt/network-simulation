# glad: the OpenGL function loader, generated once and committed (carcosa ADR-0011).
# See README.md in this folder for how it was generated and its licenses.
#
# Third-party C code: it does not get our warning flags, and its headers
# are SYSTEM headers, so warnings inside them are not reported in our code.

add_library(engine_glad STATIC
    src/gl.c
)
add_library(engine::glad ALIAS engine_glad)

target_include_directories(engine_glad SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
