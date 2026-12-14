#include <netsim/assert.hpp>
#include <netsim/ipv4_address.hpp>

#include <cstdint>

namespace netsim {

Ipv4Address mask(const Ipv4Prefix& prefix) {
    NETSIM_CORE_ASSERT(prefix.length <= Ipv4MaxPrefixLength, "IPv4 prefix length above 32");
    // Shifting a 32-bit value by 32 or more is undefined behavior in C++ (on
    // x86 the processor uses only the low 5 bits of the count, so it would
    // shift by 0 and give all ones, the opposite of the right answer). Length 0
    // is the only case that would need it, so it is answered directly.
    if (prefix.length == 0) {
        return Ipv4Address{0};
    }
    // All ones shifted left leaves `length` ones at the top: for /24 the shift
    // is 8, giving 0xFFFFFF00.
    const unsigned host_bits = Ipv4MaxPrefixLength - unsigned{prefix.length};
    return Ipv4Address{0xFFFFFFFFU << host_bits};
}

Ipv4Address network_address(const Ipv4Prefix& prefix) {
    return Ipv4Address{prefix.address.value & mask(prefix).value};
}

Ipv4Address broadcast_address(const Ipv4Prefix& prefix) {
    return Ipv4Address{prefix.address.value | ~mask(prefix).value};
}

bool contains(const Ipv4Prefix& prefix, Ipv4Address address) {
    const std::uint32_t network_mask = mask(prefix).value;
    return (address.value & network_mask) == (prefix.address.value & network_mask);
}

} // namespace netsim
