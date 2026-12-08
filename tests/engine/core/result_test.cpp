#include <engine/core/assert.hpp>
#include <engine/core/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>

using engine::core::Error;
using engine::core::Result;

namespace {

// The kind of function Result is made for: it can fail, and says why.
Result<int> parse_digit(char c) {
    if (c < '0' || c > '9') {
        return Error{std::string{"not a digit: "} + c};
    }
    return c - '0';
}

Result<void> check_positive(int n) {
    if (n <= 0) {
        return Error{"must be positive"};
    }
    return engine::core::ok();
}

} // namespace

TEST_CASE("Result holds a value on success", "[core][result]") {
    const Result<int> result = parse_digit('7');

    REQUIRE(result.has_value());
    REQUIRE(static_cast<bool>(result));
    CHECK(result.value() == 7);
}

TEST_CASE("Result holds an error on failure", "[core][result]") {
    const Result<int> result = parse_digit('x');

    REQUIRE_FALSE(result.has_value());
    REQUIRE_FALSE(static_cast<bool>(result));
    CHECK(result.error().message == "not a digit: x");
}

TEST_CASE("Result can hold a value that cannot be copied", "[core][result]") {
    Result<std::unique_ptr<int>> result = std::make_unique<int>(5);
    REQUIRE(result);

    // Move the value out: the Result no longer owns it.
    const std::unique_ptr<int> owned = std::move(result.value());

    REQUIRE(owned != nullptr);
    CHECK(*owned == 5);
}

TEST_CASE("Result<void> reports success or an error", "[core][result]") {
    const Result<void> success = check_positive(3);
    CHECK(success.has_value());

    const Result<void> failure = check_positive(-1);
    REQUIRE_FALSE(failure.has_value());
    CHECK(failure.error().message == "must be positive");

    const Result<void> default_constructed;
    CHECK(default_constructed.has_value());
}

#if NETSIM_ASSERTS_ENABLED

namespace {

int assert_count = 0;

void counting_handler(const engine::core::AssertFailure& /*failure*/) {
    ++assert_count;
}

} // namespace

// Only Result<void>::error() is tested here: after a failed assertion the test
// handler returns, and Result<void>::error() can still return safely (an empty
// Error). The other misuses would read memory that holds nothing valid.
TEST_CASE("Reading the error of a successful Result<void> asserts", "[core][result]") {
    assert_count = 0;
    engine::core::set_assert_handler(counting_handler);

    const Result<void> success = engine::core::ok();
    const Error& error = success.error();

    engine::core::set_assert_handler(nullptr);
    CHECK(assert_count == 1);
    CHECK(error.message.empty());
}

#endif
