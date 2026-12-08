#include <netsim/version.hpp>

#include <cstdio>
#include <cstdlib>
#include <string_view>

int main() {
    // %.*s prints a string_view, which is not null-terminated.
    const std::string_view version = netsim::version_string();
    std::printf("netsim %.*s\n", static_cast<int>(version.size()), version.data());
    return EXIT_SUCCESS;
}
