#include <engine/core/log.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using engine::core::LogLevel;

// These tests replace the default handler (which prints to stderr) with one
// that records the last message, so the tests can inspect it.

namespace {

int message_count = 0;
LogLevel last_level = LogLevel::Debug;
std::string last_text;
std::string last_file;
unsigned last_line = 0;

void recording_handler(const engine::core::LogMessage& message) {
    ++message_count;
    last_level = message.level;
    // message.text is only valid during this call, so copy it.
    last_text = std::string{message.text};
    last_file = message.location.file_name();
    last_line = static_cast<unsigned>(message.location.line());
}

// RAII: installs the recording handler and lets every level through for one
// test, then restores the previous state when the test ends.
struct RecordingHandlerScope {
    LogLevel previous_min_level = engine::core::min_log_level();

    RecordingHandlerScope() {
        message_count = 0;
        engine::core::set_log_handler(recording_handler);
        engine::core::set_min_log_level(LogLevel::Debug);
    }
    ~RecordingHandlerScope() {
        engine::core::set_log_handler(nullptr);
        engine::core::set_min_log_level(previous_min_level);
    }
    RecordingHandlerScope(const RecordingHandlerScope&) = delete;
    RecordingHandlerScope& operator=(const RecordingHandlerScope&) = delete;
    RecordingHandlerScope(RecordingHandlerScope&&) = delete;
    RecordingHandlerScope& operator=(RecordingHandlerScope&&) = delete;
};

} // namespace

TEST_CASE("log functions format their arguments and record the call site", "[core][log]") {
    const RecordingHandlerScope scope;

    const auto expected_line = static_cast<unsigned>(__LINE__ + 1);
    engine::core::log_info("{} + {} = {}", 1, 2, 3);

    REQUIRE(message_count == 1);
    CHECK(last_level == LogLevel::Info);
    CHECK(last_text == "1 + 2 = 3");
    CHECK(std::string_view{last_file}.ends_with("log_test.cpp"));
    CHECK(last_line == expected_line);
}

TEST_CASE("log functions accept strings and format specifications", "[core][log]") {
    const RecordingHandlerScope scope;
    const std::string name = "level_01";

    engine::core::log_info("Loaded {} in {:.2f} s", name, 0.5);

    CHECK(last_text == "Loaded level_01 in 0.50 s");
}

TEST_CASE("each log function uses its own level", "[core][log]") {
    const RecordingHandlerScope scope;

    engine::core::log_debug("message");
    CHECK(last_level == LogLevel::Debug);
    engine::core::log_info("message");
    CHECK(last_level == LogLevel::Info);
    engine::core::log_warning("message");
    CHECK(last_level == LogLevel::Warning);
    engine::core::log_error("message");
    CHECK(last_level == LogLevel::Error);
    CHECK(message_count == 4);
}

TEST_CASE("messages below the minimum level are dropped", "[core][log]") {
    const RecordingHandlerScope scope;
    engine::core::set_min_log_level(LogLevel::Warning);

    engine::core::log_debug("dropped");
    engine::core::log_info("dropped");
    REQUIRE(message_count == 0);

    engine::core::log_warning("kept");
    engine::core::log_error("kept");
    REQUIRE(message_count == 2);
}

TEST_CASE("log_level_name returns a lowercase name", "[core][log]") {
    CHECK(std::string_view{engine::core::log_level_name(LogLevel::Debug)} == "debug");
    CHECK(std::string_view{engine::core::log_level_name(LogLevel::Info)} == "info");
    CHECK(std::string_view{engine::core::log_level_name(LogLevel::Warning)} == "warning");
    CHECK(std::string_view{engine::core::log_level_name(LogLevel::Error)} == "error");
}
