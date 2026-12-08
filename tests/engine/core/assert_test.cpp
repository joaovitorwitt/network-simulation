#include <engine/core/assert.hpp>

// In builds where assertions are disabled (Release without
// NETSIM_FORCE_ASSERTS), these tests do not apply; assert_disabled_test.cpp
// covers the disabled form in every build.
#if NETSIM_ASSERTS_ENABLED

// Inside the #if: in builds without assertions nothing below uses them.
#include <catch2/catch_test_macros.hpp>

#include <string_view>

// These tests replace the default handler (which would abort the test run)
// with one that records each failure and returns.

namespace {

int failure_count = 0;
engine::core::AssertFailure last_failure{};

void recording_handler(const engine::core::AssertFailure& failure) {
    ++failure_count;
    last_failure = failure;
}

// RAII: installs the recording handler for one test and restores the default
// handler when the test ends, even if a REQUIRE fails halfway through.
struct RecordingHandlerScope {
    RecordingHandlerScope() {
        failure_count = 0;
        engine::core::set_assert_handler(recording_handler);
    }
    ~RecordingHandlerScope() { engine::core::set_assert_handler(nullptr); }
    RecordingHandlerScope(const RecordingHandlerScope&) = delete;
    RecordingHandlerScope& operator=(const RecordingHandlerScope&) = delete;
};

} // namespace

TEST_CASE("NETSIM_ASSERT does nothing when the condition is true", "[core][assert]") {
    const RecordingHandlerScope scope;
    const int value = 3;

    NETSIM_ASSERT(value == 3, "value must be 3");

    REQUIRE(failure_count == 0);
}

TEST_CASE("NETSIM_ASSERT reports a false condition with its location", "[core][assert]") {
    const RecordingHandlerScope scope;
    const int value = 2;

    const auto expected_line = static_cast<unsigned>(__LINE__ + 1);
    NETSIM_ASSERT(value == 3, "value must be 3");

    REQUIRE(failure_count == 1);
    CHECK(std::string_view{last_failure.condition} == "value == 3");
    CHECK(std::string_view{last_failure.message} == "value must be 3");
    CHECK(std::string_view{last_failure.location.file_name()}.ends_with("assert_test.cpp"));
    CHECK(last_failure.location.line() == expected_line);
}

TEST_CASE("NETSIM_ASSERT evaluates its condition exactly once", "[core][assert]") {
    const RecordingHandlerScope scope;
    int evaluations = 0;
    const auto count_and_fail = [&evaluations] {
        ++evaluations;
        return false;
    };

    NETSIM_ASSERT(count_and_fail(), "always fails");

    REQUIRE(evaluations == 1);
    REQUIRE(failure_count == 1);
}

#endif
