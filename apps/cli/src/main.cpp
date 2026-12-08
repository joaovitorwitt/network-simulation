#include <netsim/version.hpp>

#include <cstdlib>
#include <iostream>

int main() {
    std::cout << "netsim " << netsim::version_string() << '\n';
    return EXIT_SUCCESS;
}
