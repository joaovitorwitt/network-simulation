#include <netsim/assert.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/result.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>

namespace netsim {

namespace {

// Builds "invalid <what> "<text>": <reason>", so every message names the text
// it is about.
Error invalid(std::string_view what, std::string_view text, std::string_view reason) {
    std::string message = "invalid ";
    message += what;
    message += " \"";
    message += text;
    message += "\": ";
    message += reason;
    return Error{message};
}

// Reads `digits` as a decimal number from 0 to `max`. `name` says which number
// it is ("part 2", "the prefix length") for the message on failure. The Error
// holds only the reason; the caller adds which text it was.
//
// The checks go from the most basic to the most specific, so the message
// names the first thing that is wrong: "1 " has a non-digit before it has a
// value, and "0256" has a leading zero before it is too large.
Result<unsigned> read_decimal(std::string_view digits, std::string_view name, unsigned max) {
    const std::string quoted = std::string{name} + " (\"" + std::string{digits} + "\")";
    if (digits.empty()) {
        return Error{std::string{name} + " is empty"};
    }
    // std::from_chars would accept "12" out of "12 " and stop at the space, so
    // every character is checked first. This also refuses '-', '+' and spaces.
    const bool only_digits =
        std::ranges::all_of(digits, [](char c) { return (c >= '0') && (c <= '9'); });
    if (!only_digits) {
        return Error{quoted + " must contain only the digits 0 to 9"};
    }
    if ((digits.size() > 1) && (digits.front() == '0')) {
        return Error{quoted + " has a leading zero; some programs read that as octal"};
    }

    // Only digits now, so the one way from_chars can fail is a number too
    // large for unsigned (such as 99999999999): that is above max too.
    unsigned value = 0;
    // from_chars takes a [first, last) range, not a null-terminated string, so
    // a string_view (which has no '\0' at the end) is safe to pass this way.
    const char* const first = digits.data();
    const char* const last = first + digits.size();
    const std::from_chars_result read = std::from_chars(first, last, value);
    if ((read.ec != std::errc{}) || (value > max)) {
        const std::string reason = std::string{name} + " must be between 0 and " +
                                   std::to_string(max) + ", found " + std::string{digits};
        return Error{reason};
    }
    return value;
}

// Reads a dotted-decimal address. Like read_decimal, the Error holds only the
// reason.
Result<Ipv4Address> read_address(std::string_view text) {
    if (text.empty()) {
        return Error{"the address is empty"};
    }
    // Counting the dots first gives a clear message for "192.0.2" and
    // "192.0.2.1.5" before looking at any number.
    const auto parts = static_cast<std::size_t>(std::ranges::count(text, '.')) + 1;
    if (parts != Ipv4AddressSize) {
        return Error{"it has " + std::to_string(parts) + " parts; expected 4"};
    }

    std::uint32_t value = 0;
    std::size_t pos = 0; // where the current part starts
    for (std::size_t part = 0; part < Ipv4AddressSize; ++part) {
        std::size_t end = text.find('.', pos);
        if (end == std::string_view::npos) {
            end = text.size(); // the last part runs to the end of the text
        }
        const std::string name = "part " + std::to_string(part + 1);
        const Result<unsigned> number = read_decimal(text.substr(pos, end - pos), name, 255);
        if (!number) {
            return number.error();
        }
        // The first part is the most significant byte: shift what we have
        // left by 8 and put the new byte at the bottom.
        value = (value << 8U) | number.value();
        pos = end + 1;
    }
    return Ipv4Address{value};
}

} // namespace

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

std::string to_string(Ipv4Address address) {
    std::string text;
    text.reserve(15); // the longest is "255.255.255.255"
    // From the most significant byte (shift 24) to the least (shift 0).
    for (unsigned shift = 24;; shift -= 8) {
        text += std::to_string((address.value >> shift) & 0xFFU);
        if (shift == 0) {
            break;
        }
        text += '.';
    }
    return text;
}

std::string to_string(const Ipv4Prefix& prefix) {
    return to_string(prefix.address) + "/" + std::to_string(unsigned{prefix.length});
}

Result<Ipv4Address> parse_ipv4_address(std::string_view text) {
    const Result<Ipv4Address> address = read_address(text);
    if (!address) {
        return invalid("IPv4 address", text, address.error().message);
    }
    return address.value();
}

Result<Ipv4Prefix> parse_ipv4_prefix(std::string_view text) {
    constexpr std::string_view What = "IPv4 prefix";
    if (text.empty()) {
        return invalid(What, text, "the text is empty");
    }
    const std::size_t slash = text.find('/');
    if (slash == std::string_view::npos) {
        return invalid(What, text, "it needs '/' and a length, as in 192.0.2.0/24");
    }

    const Result<Ipv4Address> address = read_address(text.substr(0, slash));
    if (!address) {
        return invalid(What, text, address.error().message);
    }
    // Everything after the first '/', so a second '/' shows up as a non-digit.
    const Result<unsigned> length =
        read_decimal(text.substr(slash + 1), "the prefix length", Ipv4MaxPrefixLength);
    if (!length) {
        return invalid(What, text, length.error().message);
    }
    return Ipv4Prefix{address.value(), static_cast<std::uint8_t>(length.value())};
}

} // namespace netsim
