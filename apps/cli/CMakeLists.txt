# netsim: the command-line front end (#29). Built only with NETSIM_BUILD_DATA,
# because design files are JSON (netsim::design_json, which needs engine::data).

# cli_logic: argument parsing and the run report, with no files and no printing,
# so cli_tests can check them directly.
add_library(cli_logic STATIC
    src/arguments.cpp
    src/run.cpp
)
target_include_directories(cli_logic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(cli_logic PUBLIC netsim::design)
netsim_set_project_options(cli_logic)

add_executable(netsim_cli src/main.cpp)

# The binary is called "netsim" (netsim.exe on Windows).
set_target_properties(netsim_cli PROPERTIES OUTPUT_NAME netsim)

# engine::core for reading and writing files with UTF-8 paths on every platform.
target_link_libraries(netsim_cli PRIVATE cli_logic netsim::design_json engine::core)
netsim_set_project_options(netsim_cli)

# yyjson ships inside the program now: its license goes next to it.
netsim_copy_notices(netsim_cli)
