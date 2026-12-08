#include "engine/core/log.hpp"

#include <cstdio>
#include <string_view>

namespace engine::core {

namespace {

// "C:/dev/app/src/main.cpp" -> "main.cpp". Full paths make lines too long to
// read; the file name is enough to find the call.
std::string_view file_name_only(std::string_view path) {
    const std::size_t last_separator = path.find_last_of("/\\");
    return last_separator == std::string_view::npos ? path : path.substr(last_separator + 1);
}

void default_log_handler(const LogMessage& message) {
    const std::string_view file = file_name_only(message.location.file_name());
    // %.*s prints a string that is not null-terminated: the int before it is
    // the number of characters to print.
    // A log line that cannot be written is dropped: logging must never fail the
    // program, so the result is explicitly ignored.
    static_cast<void>(std::fprintf(stderr, "[%s] %.*s:%u: %.*s\n", log_level_name(message.level),
                                   static_cast<int>(file.size()), file.data(),
                                   static_cast<unsigned>(message.location.line()),
                                   static_cast<int>(message.text.size()), message.text.data()));
}

#ifdef NDEBUG
constexpr LogLevel DefaultMinLevel = LogLevel::Info;
#else
constexpr LogLevel DefaultMinLevel = LogLevel::Debug;
#endif

// File-local state, changed only through the functions below. Global on
// purpose: any code may log, without passing a logger around.
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
LogHandler current_handler = default_log_handler;
LogLevel current_min_level = DefaultMinLevel;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

} // namespace

void set_log_handler(LogHandler handler) {
    current_handler = handler != nullptr ? handler : default_log_handler;
}

void set_min_log_level(LogLevel level) {
    current_min_level = level;
}

LogLevel min_log_level() {
    return current_min_level;
}

const char* log_level_name(LogLevel level) {
    switch (level) {
        case LogLevel::Debug:
            return "debug";
        case LogLevel::Info:
            return "info";
        case LogLevel::Warning:
            return "warning";
        case LogLevel::Error:
            return "error";
    }
    // Only reached if level holds a value that is not one of the enumerators
    // (possible with a cast). The compiler warns if a case above is missing.
    return "unknown";
}

void write_log(LogLevel level, std::string_view text, std::source_location location) {
    if (level < current_min_level) {
        return;
    }
    current_handler(LogMessage{.level = level, .text = text, .location = location});
}

} // namespace engine::core
