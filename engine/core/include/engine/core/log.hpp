#pragma once

// Logging: messages for the developer. See carcosa ADR-0008.
//
//     log_info("Window {}x{} created", width, height);
//     log_error("Could not open {}", path);
//
// The text uses std::format syntax: each {} is replaced by the next argument.
// The format string is checked at compile time, so a wrong number of arguments
// is a compile error. The file and line of the call are captured automatically.
//
// Messages below the minimum level (set_min_log_level) are dropped before any
// formatting happens. Every message that passes goes to the log handler; the
// default handler prints it to stderr, for example:
//
//     [info] main.cpp:42: Window 1280x720 created
//
// The handler and the minimum level are global and not thread-safe: set them
// once at startup (or in a test), before other threads exist.

#include <format>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "engine/core/types.hpp"

namespace engine::core {

// Severity of a message, from least to most important.
enum class LogLevel : u8 {
    Debug,   // details useful while working on a specific problem
    Info,    // normal events worth knowing about ("document loaded")
    Warning, // something unexpected, but the program can continue normally
    Error,   // an operation failed
};

// What the log handler receives. text is only valid during the handler call:
// a handler that keeps the message must copy it (for example into a
// std::string).
struct LogMessage {
    LogLevel level;
    std::string_view text;
    std::source_location location;
};

// A function that receives every message that passes the minimum level.
using LogHandler = void (*)(const LogMessage& message);

// Replaces the log handler. Passing nullptr restores the default handler.
void set_log_handler(LogHandler handler);

// Messages below this level are dropped. Default: Debug, or Info in builds that
// define NDEBUG (Release).
void set_min_log_level(LogLevel level);
[[nodiscard]] LogLevel min_log_level();

// "debug", "info", "warning" or "error".
[[nodiscard]] const char* log_level_name(LogLevel level);

// Sends already-formatted text to the handler, if level passes the minimum.
// The log_* functions below call this; it is public for code that builds its
// own text.
void write_log(LogLevel level, std::string_view text,
               std::source_location location = std::source_location::current());

// Holds a log call's format string together with the location of the call.
//
// Why this type exists: std::source_location::current() captures the caller's
// location only when used as a default argument, and default arguments cannot
// come after a variable number of arguments (Args&&... args). So the location is
// captured when this object is created from the string literal, which happens
// at the call site. consteval means it is created at compile time, which is
// also what lets std::format_string check the format string while compiling.
template <typename... Args>
struct LogFormat {
    // Implicit on purpose, so log_info("...") converts the string literal; the
    // NOLINT comment tells clang-tidy this is deliberate.
    template <typename String>
    // NOLINTNEXTLINE(misc-explicit-constructor,cppcoreguidelines-explicit-constructor)
    consteval LogFormat(const String& format_text,
                        std::source_location call_site = std::source_location::current())
        : format(format_text), location(call_site) {}

    std::format_string<Args...> format;
    std::source_location location;
};

namespace detail {

// Formats the message and sends it to the handler. Checking the level first
// means a filtered message costs a comparison, not a formatting.
template <typename... Args>
void format_and_write(LogLevel level, const LogFormat<Args...>& format, Args&&... args) {
    if (level < min_log_level()) {
        return;
    }
    const std::string text = std::format(format.format, std::forward<Args>(args)...);
    write_log(level, text, format.location);
}

} // namespace detail

// One function per level. std::type_identity_t stops the compiler from trying
// to deduce Args from the format string; Args are deduced from the arguments
// only, and then the format string is checked against them.
template <typename... Args>
void log_debug(LogFormat<std::type_identity_t<Args>...> format, Args&&... args) {
    detail::format_and_write<Args...>(LogLevel::Debug, format, std::forward<Args>(args)...);
}

template <typename... Args>
void log_info(LogFormat<std::type_identity_t<Args>...> format, Args&&... args) {
    detail::format_and_write<Args...>(LogLevel::Info, format, std::forward<Args>(args)...);
}

template <typename... Args>
void log_warning(LogFormat<std::type_identity_t<Args>...> format, Args&&... args) {
    detail::format_and_write<Args...>(LogLevel::Warning, format, std::forward<Args>(args)...);
}

template <typename... Args>
void log_error(LogFormat<std::type_identity_t<Args>...> format, Args&&... args) {
    detail::format_and_write<Args...>(LogLevel::Error, format, std::forward<Args>(args)...);
}

} // namespace engine::core
