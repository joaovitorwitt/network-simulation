#pragma once

// Assertions: checks for bugs, active while developing. See carcosa ADR-0008.
//
//     NETSIM_ASSERT(index < count, "index out of range");
//
// If the condition is false, the assertion handler is called. The default
// handler prints the condition, the message and the source location to stderr
// and stops the program with std::abort() (a debugger stops there too).
//
// Assertions are enabled unless NDEBUG is defined (CMake defines NDEBUG in
// Release builds). The CMake option NETSIM_FORCE_ASSERTS=ON keeps them in
// every build. When disabled, the condition is not evaluated at all, so it must
// never have side effects.

#include <source_location>

// NETSIM_ASSERTS_ENABLED is 1 or 0. It can be set from outside (the build
// system does it for NETSIM_FORCE_ASSERTS); otherwise it follows NDEBUG.
#if !defined(NETSIM_ASSERTS_ENABLED)
#if defined(NDEBUG)
#define NETSIM_ASSERTS_ENABLED 0
#else
#define NETSIM_ASSERTS_ENABLED 1
#endif
#endif

namespace engine::core {

// What a failed assertion reports.
struct AssertFailure {
    const char* condition; // the condition as written in the source, e.g. "index < count"
    const char* message;
    std::source_location location; // file, line and function of the assertion
};

// A function called when an assertion fails. The default one aborts; tests
// install one that records the failure and returns, so the program continues.
using AssertHandler = void (*)(const AssertFailure& failure);

// Replaces the assertion handler. Passing nullptr restores the default handler.
void set_assert_handler(AssertHandler handler);

// Called by NETSIM_ASSERT when its condition is false. Not meant to be called
// directly.
void report_assert_failure(const AssertFailure& failure);

} // namespace engine::core

// A macro, not a function, for two reasons: it turns the condition into text
// (#condition), and it disappears completely when assertions are disabled.
// The do { ... } while (false) wrapper makes the macro behave like a single
// statement, so it works correctly inside an if/else without braces.
#if NETSIM_ASSERTS_ENABLED
#define NETSIM_ASSERT(condition, message)                                                          \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            ::engine::core::report_assert_failure(                                                 \
                {#condition, (message), std::source_location::current()});                         \
        }                                                                                          \
    } while (false)
#else
// sizeof(condition) is computed at compile time and never runs the condition,
// but it still checks that the condition compiles and avoids "unused variable"
// warnings for variables used only in assertions.
#define NETSIM_ASSERT(condition, message)                                                          \
    do {                                                                                           \
        static_cast<void>(sizeof(condition));                                                      \
        static_cast<void>(sizeof(message));                                                        \
    } while (false)
#endif
