#pragma once

// The command line of netsim, read into plain values. A pure function, with no
// files and no printing, so cli_tests can check every case without running the
// program:
//
//     netsim run <design.json> [--ping <from> <address>] [--count <n>] [--pcap <file>]
//                              [--capture <device>:<interface>]
//     netsim --help
//     netsim --version
//
//     std::vector<std::string_view> args{"run", "lab.json", "--ping", "PC-1", "192.0.2.2"};
//     Result<Arguments> parsed = parse_arguments(args);
//     if (!parsed) { print_error(parsed.error().message); return ExitBadInput; }
//
// No argument library: the grammar is small, and reading it by hand shows how
// every program sees its command line, as a list of strings (argv).

#include <netsim/ipv4_address.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace netsim::cli {

// Exit codes. A script or CI job reads these, not the text.
inline constexpr int ExitSuccess = 0;  // every ping got its reply (or there was no ping)
inline constexpr int ExitNoReply = 1;  // some ping did not get its reply
inline constexpr int ExitBadInput = 2; // wrong arguments, or a file that cannot be used

enum class Action : std::uint8_t {
    Help,    // print help_text()
    Version, // print version_text()
    Run,     // run a design
};

// --ping <from> <address>
struct PingRequest {
    std::string from; // a device name, as in the design
    Ipv4Address destination;

    friend bool operator==(const PingRequest&, const PingRequest&) = default;
};

// --capture <device>:<interface>, such as PC-A:eth0. Names only: whether they
// exist is up to the design, which run_design() checks.
struct CaptureRequest {
    std::string device;
    std::string interface_name;

    friend bool operator==(const CaptureRequest&, const CaptureRequest&) = default;
};

struct RunOptions {
    std::string design_path;
    std::optional<PingRequest> ping;
    std::uint32_t count = PingDefaultCount; // --count, 1 to PingMaxCount
    std::optional<std::string> pcap_path;
    // Empty: every link, so a frame through a switch is listed once per cable.
    std::optional<CaptureRequest> capture;

    friend bool operator==(const RunOptions&, const RunOptions&) = default;
};

struct Arguments {
    Action action = Action::Help;
    RunOptions run; // only for Action::Run

    friend bool operator==(const Arguments&, const Arguments&) = default;
};

// Reads the arguments that follow the program name (argv[1] onwards). No
// arguments at all means Help. Fails, with a message for people, on an unknown
// command or option, an option given twice, a missing or wrong value (a
// --capture without its ':' or with an empty side), --count without --ping, and
// a run without a design file.
[[nodiscard]] Result<Arguments> parse_arguments(std::span<const std::string_view> args);

// What --help prints.
[[nodiscard]] std::string_view help_text();

// What --version prints: "netsim 0.1.0".
[[nodiscard]] std::string version_text();

} // namespace netsim::cli
