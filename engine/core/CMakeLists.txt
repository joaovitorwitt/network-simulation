# engine::core: fundamental types and utilities. Depends on nothing else in
# the engine (carcosa ADR-0004). This file is also the template for new modules.

add_library(engine_core STATIC
    src/assert.cpp
    src/clock.cpp
    src/file.cpp
    src/fixed_timestep.cpp
    src/log.cpp
    src/utf8.cpp
)

# The alias is the name other targets link to. Using "engine::core" (with ::)
# makes CMake fail loudly on typos instead of silently looking for a system
# library with that name.
add_library(engine::core ALIAS engine_core)

# PUBLIC: code that links to engine_core can #include <engine/core/...>.
target_include_directories(engine_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

# Assertions normally follow NDEBUG (off in Release). NETSIM_FORCE_ASSERTS
# keeps them on. PUBLIC: NETSIM_ASSERT is expanded in the code that uses it,
# so every target that links engine_core must see the same setting.
if(NETSIM_FORCE_ASSERTS)
    target_compile_definitions(engine_core PUBLIC NETSIM_ASSERTS_ENABLED=1)
endif()

netsim_set_project_options(engine_core)
