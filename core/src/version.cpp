#include <netsim/version.hpp>

#include <string_view>

#include "version_config.hpp"

namespace netsim {

Version version() noexcept {
    return Version{
        .major = detail::VersionMajor,
        .minor = detail::VersionMinor,
        .patch = detail::VersionPatch,
    };
}

std::string_view version_string() noexcept {
    return detail::VersionString;
}

} // namespace netsim

int  badly_formatted( ){return 0;}
