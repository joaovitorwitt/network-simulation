#include <netsim/version.hpp>

#include <string_view>

#include "version_config.hpp"

namespace netsim {

Version version() noexcept {
    return Version{
        .major = detail::version_major,
        .minor = detail::version_minor,
        .patch = detail::version_patch,
    };
}

std::string_view version_string() noexcept {
    return detail::version_string;
}

} // namespace netsim
