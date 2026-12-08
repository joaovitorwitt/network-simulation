#include "engine/core/assert.hpp"

#include <cstdio>
#include <cstdlib>

namespace engine::core {

namespace {

void default_assert_handler(const AssertFailure& failure) {
    std::fprintf(stderr, "%s:%u: assertion failed: %s\n  message: %s\n  in: %s\n",
                 failure.location.file_name(), static_cast<unsigned>(failure.location.line()),
                 failure.condition, failure.message, failure.location.function_name());
    // stderr is normally unbuffered, but flush anyway: abort() does not flush.
    std::fflush(stderr);
    std::abort();
}

// The current handler. File-local (anonymous namespace), so only the functions
// below can change it.
AssertHandler current_handler = default_assert_handler;

} // namespace

void set_assert_handler(AssertHandler handler) {
    current_handler = handler != nullptr ? handler : default_assert_handler;
}

void report_assert_failure(const AssertFailure& failure) {
    current_handler(failure);
}

} // namespace engine::core
