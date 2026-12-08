# stb single-header libraries: stb_truetype (fonts, carcosa ADR-0012) and stb_image
# (PNG images, carcosa ADR-0014). See README.md in this folder for origin and license.
#
# A "single-header library": stb_truetype.c defines
# STB_TRUETYPE_IMPLEMENTATION before including the header, which compiles the
# implementation once (stb_image.c does the same for stb_image). Third-party C
# code: no netsim warning flags, and SYSTEM headers so warnings inside them are
# not reported in our code.

add_library(engine_stb_truetype STATIC
    stb_truetype.c
)
add_library(engine::stb_truetype ALIAS engine_stb_truetype)

target_include_directories(engine_stb_truetype SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

add_library(engine_stb_image STATIC
    stb_image.c
)
add_library(engine::stb_image ALIAS engine_stb_image)

target_include_directories(engine_stb_image SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
# PUBLIC: the implementation and every file including the header see the same
# options: only the PNG decoder, and no functions that open files by name (see
# stb_image.c).
target_compile_definitions(engine_stb_image PUBLIC STBI_ONLY_PNG STBI_NO_STDIO)
