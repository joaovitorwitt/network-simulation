#include <netsim/assert.hpp>

#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace netsim::detail {

void assert_failed(const char* condition, const char* message, std::source_location location) {
    // The program is about to abort: if writing the report fails there is
    // nothing better to do, so the results are explicitly ignored.
    static_cast<void>(std::fprintf(stderr, "%s:%u: assertion failed: %s\n  message: %s\n  in: %s\n",
                                   location.file_name(), static_cast<unsigned>(location.line()),
                                   condition, message, location.function_name()));
    // stderr is normally unbuffered, but flush anyway: abort() does not flush.
    static_cast<void>(std::fflush(stderr));
    std::abort();
}

} // namespace netsim::detail
