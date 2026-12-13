#include <netsim/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>

using netsim::Error;
using netsim::Result;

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
    return netsim::ok();
}

} // namespace

TEST_CASE("Result holds a value on success", "[result]") {
    const Result<int> result = parse_digit('7');

    REQUIRE(result.has_value());
    REQUIRE(static_cast<bool>(result));
    CHECK(result.value() == 7);
}

TEST_CASE("Result holds an error on failure", "[result]") {
    const Result<int> result = parse_digit('x');

    REQUIRE_FALSE(result.has_value());
    REQUIRE_FALSE(static_cast<bool>(result));
    CHECK(result.error().message == "not a digit: x");
}

TEST_CASE("Result can hold a value that cannot be copied", "[result]") {
    Result<std::unique_ptr<int>> result = std::make_unique<int>(5);
    REQUIRE(result);

    // Move the value out: the Result no longer owns it.
    const std::unique_ptr<int> owned = std::move(result.value());

    REQUIRE(owned != nullptr);
    CHECK(*owned == 5);
}

TEST_CASE("Result<void> reports success or an error", "[result]") {
    const Result<void> success = check_positive(3);
    CHECK(success.has_value());

    const Result<void> failure = check_positive(-1);
    REQUIRE_FALSE(failure.has_value());
    CHECK(failure.error().message == "must be positive");

    const Result<void> default_constructed;
    CHECK(default_constructed.has_value());
}
