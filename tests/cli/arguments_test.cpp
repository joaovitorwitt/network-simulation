#include <netsim/ipv4_address.hpp>
#include <netsim/ping.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "arguments.hpp"

using netsim::Ipv4Address;
using netsim::cli::Action;
using netsim::cli::Arguments;
using netsim::cli::parse_arguments;

namespace {

netsim::Result<Arguments> parse(std::initializer_list<std::string_view> args) {
    const std::vector<std::string_view> list{args};
    return parse_arguments(list);
}

// The error message of a parse that must fail, or "" when it did not fail.
std::string error_of(std::initializer_list<std::string_view> args) {
    const netsim::Result<Arguments> parsed = parse(args);
    return parsed ? std::string{} : parsed.error().message;
}

} // namespace

TEST_CASE("no arguments, --help and -h show the help", "[cli][arguments]") {
    for (const auto& args : {
             std::vector<std::string_view>{},
             std::vector<std::string_view>{"--help"},
             std::vector<std::string_view>{"-h"},
             std::vector<std::string_view>{"run", "lab.json", "--help"},
         }) {
        const netsim::Result<Arguments> parsed = parse_arguments(args);
        REQUIRE(parsed);
        CHECK(parsed.value().action == Action::Help);
    }
}

TEST_CASE("the version option asks for the version", "[cli][arguments]") {
    const netsim::Result<Arguments> parsed = parse({"--version"});
    REQUIRE(parsed);
    CHECK(parsed.value().action == Action::Version);
    CHECK(error_of({"--version", "run"}) == "--version takes no arguments");
    CHECK(netsim::cli::version_text().starts_with("netsim "));
}

TEST_CASE("run with only a design file uses the defaults", "[cli][arguments]") {
    const netsim::Result<Arguments> parsed = parse({"run", "lab.json"});
    REQUIRE(parsed);
    const Arguments& arguments = parsed.value();
    CHECK(arguments.action == Action::Run);
    CHECK(arguments.run.design_path == "lab.json");
    CHECK(!arguments.run.ping.has_value());
    CHECK(arguments.run.count == netsim::PingDefaultCount);
    CHECK(!arguments.run.pcap_path.has_value());
}

TEST_CASE("each run option is read", "[cli][arguments]") {
    SECTION("--ping") {
        const netsim::Result<Arguments> parsed =
            parse({"run", "lab.json", "--ping", "PC-1", "192.168.1.20"});
        REQUIRE(parsed);
        const Ipv4Address address = netsim::make_ipv4_address(192, 168, 1, 20);
        const netsim::cli::PingRequest expected{"PC-1", address};
        CHECK(parsed.value().run.ping == expected);
    }
    SECTION("--count") {
        const netsim::Result<Arguments> parsed =
            parse({"run", "lab.json", "--ping", "PC-1", "192.168.1.20", "--count", "65535"});
        REQUIRE(parsed);
        CHECK(parsed.value().run.count == 65535);
    }
    SECTION("--pcap") {
        const netsim::Result<Arguments> parsed = parse({"run", "lab.json", "--pcap", "out.pcap"});
        REQUIRE(parsed);
        CHECK(parsed.value().run.pcap_path == "out.pcap");
    }
    SECTION("--capture") {
        const netsim::Result<Arguments> parsed =
            parse({"run", "lab.json", "--capture", "PC-A:eth0"});
        REQUIRE(parsed);
        const netsim::cli::CaptureRequest expected{"PC-A", "eth0"};
        CHECK(parsed.value().run.capture == expected);
    }
    SECTION("--capture splits at the last ':'") {
        const netsim::Result<Arguments> parsed =
            parse({"run", "lab.json", "--capture", "lab:A:port1"});
        REQUIRE(parsed);
        const netsim::cli::CaptureRequest expected{"lab:A", "port1"};
        CHECK(parsed.value().run.capture == expected);
    }
    SECTION("options may come before the design file, in any order") {
        const std::vector<std::string_view> args{
            "run", "--pcap", "out.pcap", "--count", "2", "--ping", "PC-1", "10.0.0.1", "lab.json",
        };
        const netsim::Result<Arguments> parsed = parse_arguments(args);
        REQUIRE(parsed);
        const netsim::cli::RunOptions& run = parsed.value().run;
        CHECK(run.design_path == "lab.json");
        CHECK(run.count == 2);
        CHECK(run.pcap_path == "out.pcap");
        REQUIRE(run.ping.has_value());
        CHECK(run.ping.value_or(netsim::cli::PingRequest{}).from == "PC-1");
    }
}

TEST_CASE("unknown commands and options are refused", "[cli][arguments]") {
    CHECK(error_of({"ping"}) == "unknown command ping");
    CHECK(error_of({"--fast"}) == "unknown option --fast");
    CHECK(error_of({"run", "lab.json", "--fast"}) == "unknown option --fast");
}

TEST_CASE("an option without its value is refused", "[cli][arguments]") {
    CHECK(error_of({"run", "lab.json", "--pcap"}) == "--pcap needs a file name");
    CHECK(error_of({"run", "lab.json", "--pcap", "--count", "2"}) == "--pcap needs a file name");
    CHECK(error_of({"run", "lab.json", "--ping"}) ==
          "--ping needs a device name and an IPv4 address");
    CHECK(error_of({"run", "lab.json", "--ping", "PC-1"}) ==
          "--ping needs an IPv4 address after the device name");
    CHECK(error_of({"run", "lab.json", "--ping", "PC-1", "192.168.1.20", "--count"}) ==
          "--count needs a number");
    CHECK(error_of({"run", "lab.json", "--capture"}) ==
          "--capture needs <device>:<interface>, such as PC-A:eth0");
}

TEST_CASE("a capture needs a device and an interface", "[cli][arguments]") {
    for (const std::string_view text : {"PC-A", ":eth0", "PC-A:", ":"}) {
        INFO("capture: " << text);
        const std::string message = error_of({"run", "lab.json", "--capture", text});
        CHECK(message == "--capture needs <device>:<interface>, such as PC-A:eth0, not \"" +
                             std::string{text} + "\"");
    }
    CHECK(error_of({"run", "lab.json", "--capture", "A:eth0", "--capture", "B:eth0"}) ==
          "--capture is given twice");
}

TEST_CASE("the count must be from 1 to 65535", "[cli][arguments]") {
    for (const std::string_view count : {"0", "65536", "abc", "3x", "", "99999999999999999999"}) {
        INFO("count: " << count);
        const std::string message =
            error_of({"run", "lab.json", "--ping", "PC-1", "192.168.1.20", "--count", count});
        CHECK(message.starts_with("--count must be a whole number from 1 to 65535"));
    }
}

TEST_CASE("run refuses what makes no sense", "[cli][arguments]") {
    CHECK(error_of({"run"}) == "run needs a design file");
    CHECK(error_of({"run", "a.json", "b.json"}) ==
          "run takes one design file; \"b.json\" is one too many");
    CHECK(error_of({"run", "lab.json", "--count", "2"}) == "--count needs --ping");
    CHECK(error_of({"run", "lab.json", "--pcap", "a", "--pcap", "b"}) == "--pcap is given twice");
    CHECK(error_of({"run", "lab.json", "--ping", "PC-1", "192.168.1.300"})
              .starts_with("invalid IPv4 address \"192.168.1.300\""));
}

TEST_CASE("the help names every option", "[cli][arguments]") {
    const std::string_view help = netsim::cli::help_text();
    for (const std::string_view option :
         {"run", "--ping", "--count", "--pcap", "--capture", "--version"}) {
        INFO("option: " << option);
        CHECK(help.find(option) != std::string_view::npos);
    }
}
