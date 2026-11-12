#pragma once

#include <string_view>

namespace netsim {

/// Semantic version of the netsim_core library.
struct Version {
    int major;
    int minor;
    int patch;

    friend constexpr bool operator==(const Version&, const Version&) = default;
};

/// Returns the library version as numbers, e.g. {0, 1, 0}.
[[nodiscard]] Version version() noexcept;

/// Returns the library version as text, e.g. "0.1.0".
[[nodiscard]] std::string_view version_string() noexcept;

} // namespace netsim
