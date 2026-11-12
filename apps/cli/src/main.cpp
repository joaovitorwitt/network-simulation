#include <netsim/version.hpp>

#include <cstdlib>
#include <exception>
#include <iostream>

// Writing the error to std::cerr could itself throw; there is nothing better to
// do at that point, so this clang-tidy check is silenced for main only.
int main() { // NOLINT(bugprone-exception-escape)
    // Never let an exception escape main: report it and exit with an error code.
    try {
        std::cout << "netsim " << netsim::version_string() << '\n';
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        std::cerr << "netsim: fatal error: " << e.what() << '\n';
    } catch (...) {
        std::cerr << "netsim: fatal error: unknown exception\n";
    }
    return EXIT_FAILURE;
}
