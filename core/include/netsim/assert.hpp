#pragma once

// Assertions for the simulation core: checks for bugs in our own code.
//
//     NETSIM_CORE_ASSERT(offset + 2 <= buffer.size(), "checksum offset out of range");
//
// If the condition is false, the file, line, condition and message are printed
// to stderr and the program stops with std::abort() (a debugger stops there
// too).
//
// An assertion is for bugs in our code, never for bad input. A malformed packet
// is an expected input: parsers return an Error for it (see result.hpp).
//
// Assertions are enabled unless NDEBUG is defined (CMake defines NDEBUG in
// Release builds). The CMake option NETSIM_FORCE_ASSERTS=ON keeps them in every
// build. When disabled, the condition is not evaluated at all, so it must never
// have side effects.
//
// This is the core's own copy of the engine's NETSIM_ASSERT: the core never
// depends on the engine (ADR-0001, ADR-0010). The names differ so that both
// headers can be included in one file.

#include <source_location>

// NETSIM_CORE_ASSERTS_ENABLED is 1 or 0. It can be set from outside (the build
// system does it for NETSIM_FORCE_ASSERTS); otherwise it follows NDEBUG.
#ifndef NETSIM_CORE_ASSERTS_ENABLED
#ifdef NDEBUG
#define NETSIM_CORE_ASSERTS_ENABLED 0
#else
#define NETSIM_CORE_ASSERTS_ENABLED 1
#endif
#endif

namespace netsim::detail {

// Prints the failure to stderr and aborts. Called by NETSIM_CORE_ASSERT; not
// meant to be called directly.
[[noreturn]] void assert_failed(const char* condition, const char* message,
                                std::source_location location);

} // namespace netsim::detail

// A macro, not a function, for two reasons: it turns the condition into text
// (#condition), and it disappears completely when assertions are disabled.
// The do { ... } while (false) wrapper makes the macro behave like a single
// statement, so it works correctly inside an if/else without braces.
#if NETSIM_CORE_ASSERTS_ENABLED
#define NETSIM_CORE_ASSERT(condition, message)                                                     \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            ::netsim::detail::assert_failed(#condition, (message),                                 \
                                            std::source_location::current());                      \
        }                                                                                          \
    } while (false)
#else
// sizeof(condition) is computed at compile time and never runs the condition,
// but it still checks that the condition compiles and avoids "unused variable"
// warnings for variables used only in assertions.
#define NETSIM_CORE_ASSERT(condition, message)                                                     \
    do {                                                                                           \
        static_cast<void>(sizeof(condition));                                                      \
        static_cast<void>(sizeof(message));                                                        \
    } while (false)
#endif
