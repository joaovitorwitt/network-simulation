// The core is built without C++ exceptions (ADR-0006), but Catch2 and the test
// programs need them. This test proves that a test program can throw and catch
// on every platform, including WebAssembly, where Emscripten cannot catch
// exceptions unless it is told to (cmake/CompilerWarnings.cmake).

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

namespace {

void always_throws() {
    throw std::runtime_error("expected");
}

} // namespace

TEST_CASE("the test program can catch exceptions", "[exceptions]") {
    REQUIRE_THROWS_AS(always_throws(), std::runtime_error);
}
