add_executable(netsim_cli src/main.cpp)

# The binary is called "netsim" (netsim.exe on Windows).
set_target_properties(netsim_cli PROPERTIES OUTPUT_NAME netsim)

target_link_libraries(netsim_cli PRIVATE netsim::core)
netsim_set_project_options(netsim_cli)
