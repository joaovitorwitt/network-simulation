# Engine modules. Each module is a static library named engine_<module> with
# the alias engine::<module>. Dependency rules: carcosa ADR-0004.

add_subdirectory(core)
add_subdirectory(math)

if(NETSIM_BUILD_DATA)
    add_subdirectory(data)
endif()

if(NETSIM_BUILD_PLATFORM)
    add_subdirectory(platform)
endif()

if(NETSIM_BUILD_RENDER)
    add_subdirectory(render)
endif()

if(NETSIM_BUILD_DEBUG_UI)
    add_subdirectory(debug_ui)
endif()
