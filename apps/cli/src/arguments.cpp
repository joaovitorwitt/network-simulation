#include "arguments.hpp"

#include <netsim/ipv4_address.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>
#include <netsim/version.hpp>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace netsim::cli {

namespace {

bool is_option(std::string_view arg) {
    return arg.starts_with('-');
}

// The value after an option, at args[index]. A missing value, or one that is
// itself an option ("--pcap --count 2"), is an error that names what was
// expected.
Result<std::string_view> option_value(std::span<const std::string_view> args, std::size_t index,
                                      std::string_view option, std::string_view what) {
    if (index >= args.size() || is_option(args[index])) {
        const std::string message = std::string{option} + " needs " + std::string{what};
        return Error{message};
    }
    return args[index];
}

Result<std::uint32_t> read_count(std::string_view text) {
    const std::string message = "--count must be a whole number from 1 to " +
                                std::to_string(PingMaxCount) + ", not \"" + std::string{text} +
                                "\"";
    std::uint64_t value = 0;
    const char* first = text.data();
    const char* last = first + text.size();
    const std::from_chars_result read = std::from_chars(first, last, value);
    if (text.empty() || read.ec != std::errc{} || read.ptr != last || value < 1 ||
        value > PingMaxCount) {
        return Error{message};
    }
    return static_cast<std::uint32_t>(value);
}

// "PC-A:eth0". Split at the last ':', since interface names have none.
Result<CaptureRequest> read_capture(std::string_view text) {
    const std::size_t colon = text.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 == text.size()) {
        const std::string message =
            "--capture needs <device>:<interface>, such as PC-A:eth0, not \"" + std::string{text} +
            "\"";
        return Error{message};
    }
    CaptureRequest capture;
    capture.device = std::string{text.substr(0, colon)};
    capture.interface_name = std::string{text.substr(colon + 1)};
    return capture;
}

Error given_twice(std::string_view option) {
    const std::string message = std::string{option} + " is given twice";
    return Error{message};
}

// The arguments after "run".
Result<Arguments> parse_run(std::span<const std::string_view> args) {
    Arguments parsed;
    parsed.action = Action::Run;
    RunOptions& run = parsed.run;
    bool count_given = false;
    bool design_given = false;

    std::size_t i = 0;
    while (i < args.size()) {
        const std::string_view arg = args[i];
        if (arg == "--help" || arg == "-h") {
            return Arguments{};
        }
        if (arg == "--ping") {
            if (run.ping.has_value()) {
                return given_twice(arg);
            }
            const Result<std::string_view> from =
                option_value(args, i + 1, arg, "a device name and an IPv4 address");
            if (!from) {
                return from.error();
            }
            const Result<std::string_view> address =
                option_value(args, i + 2, arg, "an IPv4 address after the device name");
            if (!address) {
                return address.error();
            }
            const Result<Ipv4Address> destination = parse_ipv4_address(address.value());
            if (!destination) {
                return destination.error();
            }
            run.ping = PingRequest{std::string{from.value()}, destination.value()};
            i += 3;
        } else if (arg == "--count") {
            if (count_given) {
                return given_twice(arg);
            }
            const Result<std::string_view> text = option_value(args, i + 1, arg, "a number");
            if (!text) {
                return text.error();
            }
            const Result<std::uint32_t> count = read_count(text.value());
            if (!count) {
                return count.error();
            }
            run.count = count.value();
            count_given = true;
            i += 2;
        } else if (arg == "--pcap") {
            if (run.pcap_path.has_value()) {
                return given_twice(arg);
            }
            const Result<std::string_view> path = option_value(args, i + 1, arg, "a file name");
            if (!path) {
                return path.error();
            }
            run.pcap_path = std::string{path.value()};
            i += 2;
        } else if (arg == "--capture") {
            if (run.capture.has_value()) {
                return given_twice(arg);
            }
            const Result<std::string_view> text =
                option_value(args, i + 1, arg, "<device>:<interface>, such as PC-A:eth0");
            if (!text) {
                return text.error();
            }
            const Result<CaptureRequest> capture = read_capture(text.value());
            if (!capture) {
                return capture.error();
            }
            run.capture = capture.value();
            i += 2;
        } else if (is_option(arg)) {
            const std::string message = "unknown option " + std::string{arg};
            return Error{message};
        } else {
            if (design_given) {
                const std::string message =
                    "run takes one design file; \"" + std::string{arg} + "\" is one too many";
                return Error{message};
            }
            run.design_path = std::string{arg};
            design_given = true;
            i += 1;
        }
    }

    if (!design_given) {
        return Error{"run needs a design file"};
    }
    if (count_given && !run.ping.has_value()) {
        return Error{"--count needs --ping"};
    }
    return parsed;
}

} // namespace

Result<Arguments> parse_arguments(std::span<const std::string_view> args) {
    if (args.empty()) {
        return Arguments{};
    }
    const std::string_view first = args[0];
    if (first == "run") {
        return parse_run(args.subspan(1));
    }
    if (first == "--help" || first == "-h" || first == "--version") {
        if (args.size() > 1) {
            const std::string message = std::string{first} + " takes no arguments";
            return Error{message};
        }
        Arguments parsed;
        parsed.action = first == "--version" ? Action::Version : Action::Help;
        return parsed;
    }
    if (is_option(first)) {
        const std::string message = "unknown option " + std::string{first};
        return Error{message};
    }
    const std::string message = "unknown command " + std::string{first};
    return Error{message};
}

std::string_view help_text() {
    return "Usage:\n"
           "  netsim run <design.json> [--ping <from> <address>] [--count <n>] [--pcap <file>]\n"
           "                           [--capture <device>:<interface>]\n"
           "  netsim --help\n"
           "  netsim --version\n"
           "\n"
           "Runs a design made with netsim-designer, from time zero, without a window.\n"
           "\n"
           "Options of run:\n"
           "  --ping <from> <address>  ping <address> from the device named <from>, and run\n"
           "                           until the ping finishes\n"
           "  --count <n>              send <n> echo requests, from 1 to 65535 (default 4)\n"
           "  --pcap <file>            write the frames to <file>, for Wireshark\n"
           "  --capture <device>:<interface>\n"
           "                           list and write only what one interface saw, as\n"
           "                           tcpdump -i does: --capture PC-A:eth0\n"
           "\n"
           "Prints one line per frame (number, time in seconds, source, destination,\n"
           "protocol, length, info), then the ping results in the style of Linux ping.\n"
           "Without --capture the frames are those of every cable, so once a design has a\n"
           "switch, a frame that crosses it is listed once per cable.\n"
           "\n"
           "Exit status: 0 when every echo request got its reply, 1 when some did not,\n"
           "2 for wrong arguments or a file that cannot be used.\n";
}

std::string version_text() {
    return "netsim " + std::string{version_string()} + "\n";
}

} // namespace netsim::cli
