# Four Catch2 test executables, all run by CTest:
#   netsim_tests    the simulation core (core/)
#   design_tests    the design document (design/)
#   designer_tests  the editor's pure parts (apps/designer/)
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
    core/checksum_test.cpp
    core/dissect_test.cpp
    core/ethernet_test.cpp
    core/host_test.cpp
    core/icmp_test.cpp
    core/event_queue_test.cpp
    core/ipv4_address_test.cpp
    core/ipv4_test.cpp
    core/linux_capture_test.cpp
    core/mac_address_test.cpp
    core/network_config_test.cpp
    core/pcap_test.cpp
    core/ping_test.cpp
    core/result_test.cpp
    core/simulation_test.cpp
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
endif()

# --- design_tests ------------------------------------------------------------
# The design document (design/). No window, so it runs everywhere netsim_tests
# does, WebAssembly included.
add_executable(design_tests
    design/document_test.cpp
)
target_link_libraries(design_tests PRIVATE netsim::design Catch2::Catch2WithMain)
# Design files (netsim::design_json) need engine::data, which the WebAssembly
# build leaves out.
if(TARGET netsim_design_json)
    target_sources(design_tests PRIVATE design/document_json_test.cpp)
    target_link_libraries(design_tests PRIVATE netsim::design_json)
    # The stored designs in tests/data/designs/ and the example in docs/.
    target_compile_definitions(design_tests PRIVATE
        NETSIM_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/tests/data"
        NETSIM_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs")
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
        designer/canvas_view_test.cpp
        designer/run_session_test.cpp
    )
    target_link_libraries(designer_tests PRIVATE designer_logic Catch2::Catch2WithMain)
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
