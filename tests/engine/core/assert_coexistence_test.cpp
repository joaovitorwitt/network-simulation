// The core and the engine each have their own assertion header (the core never
// depends on the engine). The designer includes both, so they must not clash:
// different macro names, different "enabled" switches, different namespaces.
#include <engine/core/assert.hpp>
#include <netsim/assert.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("netsim and engine assertion headers can be included together", "[core][assert]") {
    const int value = 3;

    // Both conditions hold, so neither assertion fires.
    NETSIM_ASSERT(value == 3, "engine assertion");
    NETSIM_CORE_ASSERT(value == 3, "core assertion");

    CHECK(value == 3);
}
