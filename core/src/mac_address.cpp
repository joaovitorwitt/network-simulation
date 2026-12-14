#include <netsim/mac_address.hpp>
#include <netsim/result.hpp>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>

namespace netsim {

namespace {

// Builds "invalid MAC address "<text>": <reason>", so every message names the
// text it is about.
Error invalid(std::string_view text, std::string_view reason) {
    std::string message = "invalid MAC address \"";
    message += text;
    message += "\": ";
    message += reason;
    return Error{message};
}

bool is_separator(char c) {
    return (c == ':') || (c == '-');
}

} // namespace

std::string to_string(const MacAddress& address) {
    // A lookup table instead of printf("%02x"): no format string to get
    // wrong, no locale, and the same output everywhere.
    constexpr std::string_view Digits = "0123456789abcdef";

    std::string text;
    text.reserve((MacAddressSize * 3) - 1); // 6 pairs and 5 colons: 17 characters
    for (std::size_t i = 0; i < MacAddressSize; ++i) {
        if (i > 0) {
            text += ':';
        }
        const unsigned byte = address.bytes[i];
        text += Digits[byte >> 4U];   // high nibble: the first digit
        text += Digits[byte & 0x0FU]; // low nibble: the second digit
    }
    return text;
}

Result<MacAddress> parse_mac_address(std::string_view text) {
    if (text.empty()) {
        return invalid(text, "the text is empty");
    }

    MacAddress address;
    std::size_t pos = 0;   // where the next pair starts
    char separator = '\0'; // the first separator seen; the others must match it

    for (std::size_t pair = 0; pair < MacAddressSize; ++pair) {
        // Between pairs: exactly one separator.
        if (pair > 0) {
            if (pos == text.size()) {
                return invalid(text, "it has " + std::to_string(pair) + " pairs; expected 6");
            }
            const char c = text[pos];
            if (!is_separator(c)) {
                return invalid(text, "pairs must be separated by ':' or '-'");
            }
            if (separator == '\0') {
                separator = c;
            } else if (c != separator) {
                return invalid(text, "it mixes ':' and '-'; use one of them");
            }
            ++pos;
            if (pos == text.size()) {
                return invalid(text, "it ends with a separator");
            }
        }

        // The pair itself. std::from_chars reads as many hex digits as it
        // finds, never throws and ignores the locale. It stops at the first
        // character that is not a digit, so "0:" reads one digit: we must
        // check that it consumed exactly two characters. It also refuses a
        // sign, a "0x" prefix and leading spaces, which is what we want.
        const std::string_view digits = text.substr(pos, 2);
        std::uint8_t byte = 0;
        const char* const first = digits.data();
        const char* const last = first + digits.size();
        const std::from_chars_result read = std::from_chars(first, last, byte, 16);
        if ((digits.size() != 2) || (read.ec != std::errc{}) || (read.ptr != last)) {
            const std::string reason = "pair " + std::to_string(pair + 1) + " (\"" +
                                       std::string{digits} + "\") is not two hexadecimal digits";
            return invalid(text, reason);
        }
        address.bytes[pair] = byte;
        pos += 2;
    }

    // After the sixth pair the text must end.
    if (pos != text.size()) {
        if (!is_separator(text[pos])) {
            return invalid(text, "unexpected text after the sixth pair");
        }
        if (pos + 1 == text.size()) {
            return invalid(text, "it ends with a separator");
        }
        return invalid(text, "it has more than 6 pairs");
    }
    return address;
}

} // namespace netsim
