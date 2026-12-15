#include <netsim/sim_time.hpp>

#include <string>

namespace netsim {

std::string format_seconds(SimTime time) {
    std::string fraction = std::to_string(time % Second);
    fraction.insert(0, 9 - fraction.size(), '0');
    return std::to_string(time / Second) + "." + fraction;
}

} // namespace netsim
