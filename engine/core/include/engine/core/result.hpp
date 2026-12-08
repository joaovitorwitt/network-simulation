#pragma once

// Error values: how engine functions report failures without exceptions.
// See carcosa ADR-0008.
//
//     Result<Texture> load_texture(std::string_view path) {
//         if (!file_exists(path)) {
//             return Error{std::format("{} not found", path)};   // failure
//         }
//         ...
//         return texture;                                         // success
//     }
//
//     Result<Texture> texture = load_texture("router.png");
//     if (!texture) {
//         log_error("{}", texture.error().message);
//         return;
//     }
//     draw(texture.value());
//
// A Result holds either a value or an Error, never both. Functions that return
// nothing on success return Result<void>, and `return ok();` on success.
//
// Results are [[nodiscard]]: ignoring one is a compiler warning (an error in
// CI), so a failure cannot be silently dropped.
//
// Reading value() of a failed Result, or error() of a successful one, is a bug
// and triggers NETSIM_ASSERT. Always check first.

#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "engine/core/assert.hpp"

namespace engine::core {

// Describes a failure. message is meant for people (logs, error dialogs).
// More fields, such as an error code, can be added when a caller needs to react
// differently to different failures.
struct Error {
    std::string message;
};

template <typename T>
class [[nodiscard]] Result {
    static_assert(!std::is_same_v<T, Error>,
                  "Result<Error> is ambiguous: is it a value or an error?");
    static_assert(!std::is_reference_v<T>, "Result cannot hold a reference; use a pointer");

  public:
    // Both constructors are implicit on purpose, so a function returning
    // Result<T> can write `return value;` or `return Error{...};`.
    // NOLINTNEXTLINE(misc-explicit-constructor,cppcoreguidelines-explicit-constructor)
    Result(T value) : storage_(std::move(value)) {}
    // NOLINTNEXTLINE(misc-explicit-constructor,cppcoreguidelines-explicit-constructor)
    Result(Error error) : storage_(std::move(error)) {}

    // True when this Result holds a value (success).
    [[nodiscard]] bool has_value() const { return std::holds_alternative<T>(storage_); }

    // Lets callers write `if (result)` or `if (!result)`. explicit prevents
    // accidental conversions such as `int n = result;`.
    explicit operator bool() const { return has_value(); }

    // The value. To take ownership of a value that cannot be copied (such as a
    // std::unique_ptr), move it out: `auto p = std::move(result.value());`.
    [[nodiscard]] T& value() {
        NETSIM_ASSERT(has_value(), "Result::value() called on a failed Result");
        return *std::get_if<T>(&storage_);
    }
    [[nodiscard]] const T& value() const {
        NETSIM_ASSERT(has_value(), "Result::value() called on a failed Result");
        return *std::get_if<T>(&storage_);
    }

    [[nodiscard]] const Error& error() const {
        NETSIM_ASSERT(!has_value(), "Result::error() called on a successful Result");
        return *std::get_if<Error>(&storage_);
    }

  private:
    // std::variant holds exactly one of its types at a time, like a C union
    // that also remembers which member is active.
    std::variant<T, Error> storage_;
};

// Result for operations that return nothing on success.
template <>
class [[nodiscard]] Result<void> {
  public:
    // Default-constructed means success: `return {};` or `return ok();`.
    Result() = default;
    // NOLINTNEXTLINE(misc-explicit-constructor,cppcoreguidelines-explicit-constructor)
    Result(Error error) : failure_(std::move(error)), failed_(true) {}

    [[nodiscard]] bool has_value() const { return !failed_; }

    explicit operator bool() const { return has_value(); }

    [[nodiscard]] const Error& error() const {
        NETSIM_ASSERT(failed_, "Result::error() called on a successful Result");
        return failure_;
    }

  private:
    Error failure_;
    bool failed_ = false;
};

// A successful Result<void>, for readability: `return ok();`.
[[nodiscard]] inline Result<void> ok() {
    return {};
}

} // namespace engine::core
