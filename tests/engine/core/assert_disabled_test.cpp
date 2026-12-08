// Tests the disabled form of NETSIM_ASSERT (what Release builds use) in every
// build: this file turns assertions off for itself only, before including the
// header. Each .cpp file is compiled separately (a translation unit), so this
// does not affect any other file.
#undef NETSIM_ASSERTS_ENABLED
#define NETSIM_ASSERTS_ENABLED 0

#include <engine/core/assert.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {

int failure_count = 0;
int evaluations = 0;

void counting_handler(const engine::core::AssertFailure& /*failure*/) {
    ++failure_count;
}

// A condition with a visible side effect: if it ever runs, evaluations grows.
bool count_and_fail() {
    ++evaluations;
    return false;
}

} // namespace

TEST_CASE("Disabled NETSIM_ASSERT neither evaluates its condition nor reports", "[core][assert]") {
    failure_count = 0;
    evaluations = 0;
    engine::core::set_assert_handler(counting_handler);

    NETSIM_ASSERT(count_and_fail(), "never evaluated");

    engine::core::set_assert_handler(nullptr);
    REQUIRE(evaluations == 0);
    REQUIRE(failure_count == 0);

    // Calling the condition directly does count, which proves that the 0 above
    // means "not evaluated" and not "the counter does not work".
    // "== false" instead of REQUIRE_FALSE: here clang-tidy's analyzer reports a
    // false positive inside Catch2's REQUIRE_FALSE implementation.
    REQUIRE(count_and_fail() == false);
    REQUIRE(evaluations == 1);
}
