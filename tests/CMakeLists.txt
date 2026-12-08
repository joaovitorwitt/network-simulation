include(FetchContent)

# Catch2 pinned to an exact release tag. SYSTEM marks its headers as system
# headers, so our strict warnings are not reported for its code.
FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.16.1
    GIT_SHALLOW TRUE
    SYSTEM)
FetchContent_MakeAvailable(Catch2)

# Catch2 uses exceptions internally (see netsim_enable_exceptions).
netsim_enable_exceptions(Catch2)
netsim_enable_exceptions(Catch2WithMain)

add_executable(netsim_tests version_test.cpp)

# Catch2::Catch2WithMain provides main(); we only write TEST_CASEs.
target_link_libraries(netsim_tests PRIVATE netsim::core Catch2::Catch2WithMain)
netsim_set_test_options(netsim_tests)

# Register every TEST_CASE as its own CTest test.
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)
catch_discover_tests(netsim_tests)
