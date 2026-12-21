# Five Catch2 test executables, all run by CTest:
#   netsim_tests    the simulation core (core/)
#   design_tests    the design document (design/)
#   designer_tests  the editor's pure parts (apps/designer/)
#   cli_tests       the CLI's argument parsing and run report (apps/cli/)
#   engine_tests    the engine modules (engine/), copied from carcosa v0.1.0 (ADR-0005)

# Catch2 is declared (pinned by URL and SHA256) in cmake/Dependencies.cmake.
FetchContent_MakeAvailable(Catch2)

# Catch2 uses exceptions internally (see netsim_enable_exceptions).
netsim_enable_exceptions(Catch2)
netsim_enable_exceptions(Catch2WithMain)

# Catch.cmake registers every TEST_CASE as its own CTest test.
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)

# --- netsim_tests ------------------------------------------------------------
add_executable(netsim_tests
    core/arp_test.cpp
    core/bytes_test.cpp
    core/capture_interface_test.cpp
    core/checksum_test.cpp
    core/dissect_test.cpp
    core/ethernet_test.cpp
    core/forwarding_test.cpp
    core/host_test.cpp
    core/icmp_test.cpp
    core/event_queue_test.cpp
    core/ipv4_address_test.cpp
    core/ipv4_test.cpp
    core/linux_bridge_test.cpp
    core/linux_capture.cpp
    core/linux_capture_test.cpp
    core/linux_router_test.cpp
    core/mac_address_test.cpp
    core/network_config_test.cpp
    core/pcap_test.cpp
    core/ping_test.cpp
    core/ping_text_test.cpp
    core/problem_messages_test.cpp
    core/result_test.cpp
    core/router_test.cpp
    core/sim_time_test.cpp
    core/simulation_test.cpp
    core/subnet_warnings_test.cpp
    core/switch_loop_test.cpp
    core/switch_test.cpp
    exceptions_test.cpp
    version_test.cpp
)

# Catch2::Catch2WithMain provides main(); we only write TEST_CASEs.
target_link_libraries(netsim_tests PRIVATE netsim::core Catch2::Catch2WithMain)
netsim_set_test_options(netsim_tests)
# Where the tests find the files they read, such as the real captures in
# tests/data/captures/. The test code reads them; the core never touches files.
target_compile_definitions(netsim_tests PRIVATE
    NETSIM_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/tests/data")
# A WebAssembly program sees an in-memory file system by default. NODERAWFS gives
# it the real one through Node.js: catch_discover_tests asks the program to write
# its list of tests to a file, which CMake then reads, and the tests read
# tests/data/.
if(EMSCRIPTEN)
    target_link_options(netsim_tests PRIVATE -sNODERAWFS=1)
endif()
catch_discover_tests(netsim_tests)

# --- tshark checks -------------------------------------------------------------
# Our pcap files opened by the real Wireshark (tshark, its command-line version):
# write_test_captures writes them, tools/check-capture-with-tshark.cmake checks
# each one. Skipped (not failed) when tshark is not installed, unless
# NETSIM_REQUIRE_TSHARK is on, as in CI. No tshark in WebAssembly.
if(NOT EMSCRIPTEN)
    find_program(NETSIM_TSHARK tshark DOC "tshark, for the pcap tests")
    if(NETSIM_REQUIRE_TSHARK AND NOT NETSIM_TSHARK)
        message(FATAL_ERROR "NETSIM_REQUIRE_TSHARK is on, but tshark was not found")
    endif()

    add_executable(write_test_captures tshark/write_test_captures.cpp)
    target_link_libraries(write_test_captures PRIVATE netsim::core)
    netsim_set_test_options(write_test_captures)

    # A fixture: CTest runs it before every test that requires test_captures.
    set(NETSIM_CAPTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/captures")
    file(MAKE_DIRECTORY "${NETSIM_CAPTURE_DIR}")
    add_test(NAME tshark_write_test_captures COMMAND write_test_captures "${NETSIM_CAPTURE_DIR}")
    set_tests_properties(tshark_write_test_captures PROPERTIES FIXTURES_SETUP test_captures)

    # Adds a CTest test that checks one pcap file with tshark:
    #
    #     netsim_add_tshark_test(NAME n CAPTURE path FRAMES n [PROBLEMS n] [FIXTURE f])
    #
    # FRAMES is how many frames the file must hold; PROBLEMS how many of them
    # must have a problem (0 by default; more to prove a broken file is noticed).
    # FIXTURE names the CTest fixture that creates the file, if any.
    function(netsim_add_tshark_test)
        cmake_parse_arguments(PARSE_ARGV 0 arg "" "NAME;CAPTURE;FRAMES;PROBLEMS;FIXTURE" "")
        if(NOT DEFINED arg_PROBLEMS)
            set(arg_PROBLEMS 0)
        endif()
        add_test(NAME "tshark_${arg_NAME}"
                 COMMAND "${CMAKE_COMMAND}" "-DTSHARK=${NETSIM_TSHARK}"
                         "-DCAPTURE=${arg_CAPTURE}" "-DFRAMES=${arg_FRAMES}"
                         "-DPROBLEMS=${arg_PROBLEMS}"
                         -P "${PROJECT_SOURCE_DIR}/tools/check-capture-with-tshark.cmake")
        set_tests_properties("tshark_${arg_NAME}" PROPERTIES
            SKIP_REGULAR_EXPRESSION "SKIPPED: tshark not found")
        if(DEFINED arg_FIXTURE)
            set_tests_properties("tshark_${arg_NAME}" PROPERTIES FIXTURES_REQUIRED "${arg_FIXTURE}")
        endif()
    endfunction()

    # Two ARP frames, then 4 echo requests and their 4 replies.
    netsim_add_tshark_test(NAME ping CAPTURE "${NETSIM_CAPTURE_DIR}/ping.pcap"
                           FRAMES 10 FIXTURE test_captures)
    # A broken checksum must be noticed, or the test above proves nothing.
    netsim_add_tshark_test(NAME bad_ip_checksum
                           CAPTURE "${NETSIM_CAPTURE_DIR}/ping-bad-ip-checksum.pcap"
                           FRAMES 10 PROBLEMS 1 FIXTURE test_captures)
    netsim_add_tshark_test(NAME bad_icmp_checksum
                           CAPTURE "${NETSIM_CAPTURE_DIR}/ping-bad-icmp-checksum.pcap"
                           FRAMES 10 PROBLEMS 1 FIXTURE test_captures)
    # The real Linux ping (tests/data/captures/README.md): the check itself
    # must find nothing wrong with reality.
    netsim_add_tshark_test(NAME linux_ping
                           CAPTURE "${PROJECT_SOURCE_DIR}/tests/data/captures/ping-linux.pcap"
                           FRAMES 12)
    # The same ping across a switch, on each host's cable: A's and B's see the
    # ARP exchange and the 8 echo messages, C's only the broadcast ARP request.
    netsim_add_tshark_test(NAME bridge_a CAPTURE "${NETSIM_CAPTURE_DIR}/bridge-a.pcap"
                           FRAMES 10 FIXTURE test_captures)
    netsim_add_tshark_test(NAME bridge_b CAPTURE "${NETSIM_CAPTURE_DIR}/bridge-b.pcap"
                           FRAMES 10 FIXTURE test_captures)
    netsim_add_tshark_test(NAME bridge_c CAPTURE "${NETSIM_CAPTURE_DIR}/bridge-c.pcap"
                           FRAMES 1 FIXTURE test_captures)
    # And across a real Linux bridge, with B's re-check of A (ADR-0012).
    foreach(host a b)
        netsim_add_tshark_test(NAME linux_bridge_${host}
            CAPTURE "${PROJECT_SOURCE_DIR}/tests/data/captures/bridge-linux-${host}.pcap"
            FRAMES 12)
    endforeach()
    netsim_add_tshark_test(NAME linux_bridge_c
                           CAPTURE "${PROJECT_SOURCE_DIR}/tests/data/captures/bridge-linux-c.pcap"
                           FRAMES 1)
    # One of each ICMP error, with the packet it quotes, on A's interface.
    netsim_add_tshark_test(NAME icmp_errors CAPTURE "${NETSIM_CAPTURE_DIR}/icmp-errors.pcap"
                           FRAMES 10 FIXTURE test_captures)
endif()

# --- netsim (the CLI) ---------------------------------------------------------
# cli_tests checks argument parsing and the run report as functions; the tests
# below run the real program, as a user or a script would, and check its exit
# status, its output against golden files and its pcap with tshark.
if(TARGET netsim_cli)
    add_executable(cli_tests
        cli/arguments_test.cpp
        cli/run_test.cpp
    )
    target_link_libraries(cli_tests PRIVATE cli_logic Catch2::Catch2WithMain)
    netsim_set_test_options(cli_tests)
    catch_discover_tests(cli_tests)

    set(NETSIM_CLI_DIR "${CMAKE_CURRENT_BINARY_DIR}/cli")
    file(MAKE_DIRECTORY "${NETSIM_CLI_DIR}")
    set(NETSIM_EXAMPLE "${PROJECT_SOURCE_DIR}/examples/two-hosts.json")

    # Adds a CTest test that runs netsim once (tools/check-cli-run.cmake):
    #
    #     netsim_add_cli_test(NAME n ARGS a|b|c EXIT code [STDOUT file] [STDOUT_REGEX r]
    #                         [PCAP file] [PCAP_EXPECTED file] [STDERR_REGEX r])
    function(netsim_add_cli_test)
        cmake_parse_arguments(PARSE_ARGV 0 arg ""
            "NAME;ARGS;EXIT;STDOUT;STDOUT_REGEX;PCAP;PCAP_EXPECTED;STDERR_REGEX" "")
        set(definitions "-DNETSIM=$<TARGET_FILE:netsim_cli>" "-DARGS=${arg_ARGS}"
                        "-DEXIT=${arg_EXIT}")
        foreach(key IN ITEMS STDOUT STDOUT_REGEX PCAP PCAP_EXPECTED STDERR_REGEX)
            if(DEFINED arg_${key})
                list(APPEND definitions "-D${key}=${arg_${key}}")
            endif()
        endforeach()
        add_test(NAME "cli_${arg_NAME}"
                 COMMAND "${CMAKE_COMMAND}" ${definitions}
                         -P "${PROJECT_SOURCE_DIR}/tools/check-cli-run.cmake"
                 WORKING_DIRECTORY "${NETSIM_CLI_DIR}")
    endfunction()

    # The golden test: the example design, one ping. Text and pcap must be the
    # stored ones, byte for byte, on every platform (line endings aside).
    netsim_add_cli_test(NAME golden_ping
        ARGS "run|${NETSIM_EXAMPLE}|--ping|PC-1|192.168.1.20|--pcap|${NETSIM_CLI_DIR}/ping.pcap"
        EXIT 0
        STDOUT "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/two-hosts-ping.txt"
        PCAP "${NETSIM_CLI_DIR}/ping.pcap"
        PCAP_EXPECTED "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/two-hosts-ping.pcap")
    set_tests_properties(cli_golden_ping PROPERTIES FIXTURES_SETUP cli_capture)
    # The pcap the CLI wrote, opened by the real Wireshark.
    if(COMMAND netsim_add_tshark_test)
        netsim_add_tshark_test(NAME cli_ping CAPTURE "${NETSIM_CLI_DIR}/ping.pcap"
                               FRAMES 10 FIXTURE cli_capture)
    endif()

    # Three hosts on a switch. Every frame is captured on each cable it crosses
    # (capture_all_links), so it appears twice, and the ARP request three
    # times: the switch floods it to PC-B and PC-C.
    netsim_add_cli_test(NAME golden_switch_ping
        ARGS "run|${PROJECT_SOURCE_DIR}/examples/three-hosts-switch.json|--ping|PC-A|192.0.2.2|--pcap|${NETSIM_CLI_DIR}/switch-ping.pcap"
        EXIT 0
        STDOUT "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/three-hosts-switch-ping.txt"
        PCAP "${NETSIM_CLI_DIR}/switch-ping.pcap"
        PCAP_EXPECTED "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/three-hosts-switch-ping.pcap")
    set_tests_properties(cli_golden_switch_ping PROPERTIES FIXTURES_SETUP cli_switch_capture)
    if(COMMAND netsim_add_tshark_test)
        netsim_add_tshark_test(NAME cli_switch_ping CAPTURE "${NETSIM_CLI_DIR}/switch-ping.pcap"
                               FRAMES 21 FIXTURE cli_switch_capture)
    endif()
    # The same run captured on one interface, as tcpdump -i does: C's eth0 saw
    # only the ARP request the switch flooded, stamped when it arrived; A's
    # eth0 saw the whole ping once.
    netsim_add_cli_test(NAME golden_capture_c
        ARGS "run|${PROJECT_SOURCE_DIR}/examples/three-hosts-switch.json|--ping|PC-A|192.0.2.2|--capture|PC-C:eth0|--pcap|${NETSIM_CLI_DIR}/capture-c.pcap"
        EXIT 0
        STDOUT "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/three-hosts-switch-capture-c.txt"
        PCAP "${NETSIM_CLI_DIR}/capture-c.pcap"
        PCAP_EXPECTED "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/three-hosts-switch-capture-c.pcap")
    set_tests_properties(cli_golden_capture_c PROPERTIES FIXTURES_SETUP cli_capture_c)
    netsim_add_cli_test(NAME golden_capture_a
        ARGS "run|${PROJECT_SOURCE_DIR}/examples/three-hosts-switch.json|--ping|PC-A|192.0.2.2|--capture|PC-A:eth0|--pcap|${NETSIM_CLI_DIR}/capture-a.pcap"
        EXIT 0
        STDOUT "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/three-hosts-switch-capture-a.txt"
        PCAP "${NETSIM_CLI_DIR}/capture-a.pcap"
        PCAP_EXPECTED "${CMAKE_CURRENT_SOURCE_DIR}/data/cli/three-hosts-switch-capture-a.pcap")
    set_tests_properties(cli_golden_capture_a PROPERTIES FIXTURES_SETUP cli_capture_a)
    if(COMMAND netsim_add_tshark_test)
        netsim_add_tshark_test(NAME cli_capture_c CAPTURE "${NETSIM_CLI_DIR}/capture-c.pcap"
                               FRAMES 1 FIXTURE cli_capture_c)
        netsim_add_tshark_test(NAME cli_capture_a CAPTURE "${NETSIM_CLI_DIR}/capture-a.pcap"
                               FRAMES 10 FIXTURE cli_capture_a)
    endif()
    # A name the design does not have: exit 2, and the message lists the names.
    netsim_add_cli_test(NAME exit_unknown_capture_device
        ARGS "run|${PROJECT_SOURCE_DIR}/examples/three-hosts-switch.json|--capture|PC-D:eth0"
        EXIT 2 STDERR_REGEX "no device is named .PC-D.; the devices are PC-A, PC-B, PC-C and SW-1")
    netsim_add_cli_test(NAME exit_unknown_capture_interface
        ARGS "run|${PROJECT_SOURCE_DIR}/examples/three-hosts-switch.json|--capture|SW-1:eth0"
        EXIT 2 STDERR_REGEX "has no interface .eth0.; it has port1, port2, port3, port4, port5, port6, port7 and port8")

    # The version 1 scenario (tests/design/scenario_test.cpp) with the program
    # itself, which cannot set a gateway: the design without it fails, seen
    # from PC-B's interface (the requests arrive, no reply leaves), and the
    # design with it works. Each capture is read by the real Wireshark.
    set(NETSIM_DESIGNS "${CMAKE_CURRENT_SOURCE_DIR}/data/designs")
    netsim_add_cli_test(NAME scenario_forgotten_gateway
        ARGS "run|${NETSIM_DESIGNS}/two-subnets-forgotten-gateway.json|--ping|PC-A|198.51.100.10|--capture|PC-B:eth0|--pcap|${NETSIM_CLI_DIR}/forgotten.pcap"
        EXIT 1
        STDOUT_REGEX "4 packets transmitted, 0 received"
        PCAP "${NETSIM_CLI_DIR}/forgotten.pcap")
    set_tests_properties(cli_scenario_forgotten_gateway PROPERTIES FIXTURES_SETUP cli_forgotten)
    netsim_add_cli_test(NAME scenario_gateway_set
        ARGS "run|${NETSIM_DESIGNS}/version-1-scenario.json|--ping|PC-A|198.51.100.10|--pcap|${NETSIM_CLI_DIR}/scenario.pcap"
        EXIT 0
        STDOUT_REGEX "4 packets transmitted, 4 received"
        PCAP "${NETSIM_CLI_DIR}/scenario.pcap")
    set_tests_properties(cli_scenario_gateway_set PROPERTIES FIXTURES_SETUP cli_scenario)
    netsim_add_cli_test(NAME scenario_routing_loop
        ARGS "run|${NETSIM_DESIGNS}/routing-loop.json|--ping|PC-A|203.0.113.9|--count|1|--pcap|${NETSIM_CLI_DIR}/loop.pcap"
        EXIT 1
        STDOUT_REGEX "From 10[.]0[.]0[.]2 icmp_seq=1 Time to live exceeded"
        PCAP "${NETSIM_CLI_DIR}/loop.pcap")
    set_tests_properties(cli_scenario_routing_loop PROPERTIES FIXTURES_SETUP cli_loop)
    if(COMMAND netsim_add_tshark_test)
        # ARP from R-1 and PC-B's answer, then the 4 requests.
        netsim_add_tshark_test(NAME cli_scenario_forgotten
                               CAPTURE "${NETSIM_CLI_DIR}/forgotten.pcap"
                               FRAMES 6 FIXTURE cli_forgotten)
        # Every cable: 8 ARP frames, then 4 requests and 4 replies, 4 cables each.
        netsim_add_tshark_test(NAME cli_scenario CAPTURE "${NETSIM_CLI_DIR}/scenario.pcap"
                               FRAMES 40 FIXTURE cli_scenario)
        netsim_add_tshark_test(NAME cli_routing_loop CAPTURE "${NETSIM_CLI_DIR}/loop.pcap"
                               FRAMES 70 FIXTURE cli_loop)
    endif()
    # The three exit codes. 1: nobody has 192.168.1.30, so ARP gets no answer.
    netsim_add_cli_test(NAME exit_no_reply
        ARGS "run|${NETSIM_EXAMPLE}|--ping|PC-1|192.168.1.30|--count|2"
        EXIT 1
        STDOUT_REGEX "Destination Host Unreachable.*2 packets transmitted, 0 received")
    # 2: arguments that make no sense, a file that does not exist, a device
    # that does not exist.
    netsim_add_cli_test(NAME exit_bad_arguments ARGS "run|${NETSIM_EXAMPLE}|--count|0"
        EXIT 2 STDERR_REGEX "--count must be")
    netsim_add_cli_test(NAME exit_missing_file ARGS "run|${NETSIM_CLI_DIR}/no-such-design.json"
        EXIT 2 STDERR_REGEX "no-such-design.json")
    netsim_add_cli_test(NAME exit_unknown_device
        ARGS "run|${NETSIM_EXAMPLE}|--ping|PC-9|192.168.1.20"
        EXIT 2 STDERR_REGEX "no device is named .PC-9.")
    # No arguments shows the help; --version what the program printed before #29.
    netsim_add_cli_test(NAME help_without_arguments ARGS "" EXIT 0 STDOUT_REGEX "^Usage:")
    netsim_add_cli_test(NAME version ARGS "--version" EXIT 0
        STDOUT_REGEX "^netsim [0-9]+[.][0-9]+[.][0-9]+")
endif()

# --- design_tests ------------------------------------------------------------
# The design document (design/). No window, so it runs everywhere netsim_tests
# does, WebAssembly included.
add_executable(design_tests
    design/document_test.cpp
    design/history_test.cpp
    design/scenario_test.cpp
)
target_link_libraries(design_tests PRIVATE netsim::design Catch2::Catch2WithMain)
# Design files (netsim::design_json) need engine::data, which the WebAssembly
# build leaves out.
if(TARGET netsim_design_json)
    target_sources(design_tests PRIVATE design/document_json_test.cpp
                                        design/scenario_files_test.cpp)
    target_link_libraries(design_tests PRIVATE netsim::design_json)
    # The stored designs in tests/data/designs/, the examples in docs/ and the
    # designs in examples/.
    target_compile_definitions(design_tests PRIVATE
        NETSIM_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/tests/data"
        NETSIM_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs"
        NETSIM_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
endif()
netsim_set_test_options(design_tests)
if(EMSCRIPTEN)
    target_link_options(design_tests PRIVATE -sNODERAWFS=1)
endif()
catch_discover_tests(design_tests)

# --- designer_tests ----------------------------------------------------------
# The editor's pure parts (apps/designer/, designer_logic): geometry and hit
# testing, no window. Exists only when the editor is built.
if(TARGET designer_logic)
    add_executable(designer_tests
        designer/cable_tool_test.cpp
        designer/canvas_view_test.cpp
        designer/document_file_test.cpp
        designer/edit_history_test.cpp
        designer/example_designs_test.cpp
        designer/frame_inspector_test.cpp
        designer/large_design_test.cpp
        designer/live_tables_test.cpp
        designer/packet_comparison_test.cpp
        designer/properties_test.cpp
        designer/queues_test.cpp
        designer/run_session_test.cpp
    )
    target_link_libraries(designer_tests PRIVATE designer_logic netsim::design_json
                                                 Catch2::Catch2WithMain)
    # The designs in examples/ (File > Examples).
    target_compile_definitions(designer_tests PRIVATE
        NETSIM_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
    netsim_set_test_options(designer_tests)
    catch_discover_tests(designer_tests)
endif()

# --- engine_tests ------------------------------------------------------------
# Off in the emscripten preset: the WebAssembly build checks the core only.
if(NETSIM_BUILD_ENGINE_TESTS)
    add_executable(engine_tests
        engine/core/assert_coexistence_test.cpp
        engine/core/assert_disabled_test.cpp
        engine/core/assert_test.cpp
        engine/core/clock_test.cpp
        engine/core/file_test.cpp
        engine/core/fixed_timestep_test.cpp
        engine/core/log_test.cpp
        engine/core/result_test.cpp
        engine/core/utf8_test.cpp
        engine/math/mat4_test.cpp
        engine/math/vec2_test.cpp
        engine/math/vec3_vec4_test.cpp
    )

    if(NETSIM_BUILD_DATA)
        target_sources(engine_tests PRIVATE
            engine/data/image_test.cpp
            engine/data/json_test.cpp
        )
        target_link_libraries(engine_tests PRIVATE engine::data)
    endif()

    # Platform tests only exist when the platform module is built.
    if(NETSIM_BUILD_PLATFORM)
        target_sources(engine_tests PRIVATE
            engine/platform/input_test.cpp
            engine/platform/paths_test.cpp
            engine/platform/platform_test.cpp
            engine/platform/window_test.cpp
        )
        # SDL3 directly too: the input tests push synthetic SDL events.
        target_link_libraries(engine_tests PRIVATE engine::platform SDL3::SDL3)
    endif()

    # CI machines have no GPU: these tests only check what works without one.
    if(NETSIM_BUILD_RENDER)
        target_sources(engine_tests PRIVATE
            engine/render/camera_2d_test.cpp
            engine/render/context_test.cpp
            engine/render/font_test.cpp
            engine/render/quad_list_test.cpp
            engine/render/shader_test.cpp
        )
        target_link_libraries(engine_tests PRIVATE engine::render)
    endif()

    # netsim::core only for engine/core/assert_coexistence_test.cpp, which checks
    # that the core's and the engine's assertion headers can be included together.
    target_link_libraries(engine_tests PRIVATE engine::core engine::math netsim::core
                                               Catch2::Catch2WithMain)
    netsim_set_test_options(engine_tests)
    # The font tests read the fonts in assets/.
    netsim_copy_assets(engine_tests)

    # PRE_TEST: the list of tests is read when ctest runs, not right after linking.
    catch_discover_tests(engine_tests DISCOVERY_MODE PRE_TEST)
endif()

# --- netsim-designer smoke test ----------------------------------------------
# Starts the editor without a screen and checks that it exits cleanly: proves
# that the program links and starts on every CI machine (no GPU there).
if(TARGET netsim_designer)
    add_test(NAME designer_smoke_test COMMAND netsim_designer --smoke-test)
endif()
