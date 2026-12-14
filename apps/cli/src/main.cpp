// netsim: the command-line front end (#29). Every scenario becomes a script,
// and CI checks the whole program end to end without a window.
//
// This file only talks to the outside world: it turns argv into strings, reads
// the design file, writes the pcap file and prints. The decisions live in
// arguments.cpp and run.cpp, which cli_tests checks directly.

#include <engine/core/file.hpp>
#include <engine/core/result.hpp>
#include <netsim/design/document.hpp>
#include <netsim/design/document_json.hpp>
#include <netsim/result.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "arguments.hpp"
#include "run.hpp"

namespace {

using netsim::cli::ExitBadInput;

int fail(const std::string& message) {
    std::cerr << "netsim: " << message << "\n";
    return ExitBadInput;
}

int run(const netsim::cli::RunOptions& options) {
    const engine::core::Result<std::vector<std::uint8_t>> bytes =
        engine::core::read_file(options.design_path);
    if (!bytes) {
        return fail(bytes.error().message);
    }
    const std::vector<std::uint8_t>& data = bytes.value();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes seen as chars
    const std::string_view text{reinterpret_cast<const char*>(data.data()), data.size()};
    const netsim::Result<netsim::design::Document> doc =
        netsim::design::document_from_json(text, options.design_path);
    if (!doc) {
        return fail(doc.error().message);
    }

    const netsim::cli::RunReport report = netsim::cli::run_design(doc.value(), options);
    std::cout << report.output;
    std::cout.flush();
    std::cerr << report.errors;
    if (report.exit_code == ExitBadInput) {
        return report.exit_code;
    }
    if (options.pcap_path.has_value()) {
        const engine::core::Result<void> written =
            engine::core::write_file(*options.pcap_path, report.pcap);
        if (!written) {
            return fail(written.error().message);
        }
    }
    return report.exit_code;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char*> raw{argv, static_cast<std::size_t>(argc)};
    std::vector<std::string_view> args;
    for (std::size_t i = 1; i < raw.size(); ++i) {
        args.emplace_back(raw[i]);
    }

    const netsim::Result<netsim::cli::Arguments> parsed = netsim::cli::parse_arguments(args);
    if (!parsed) {
        std::cerr << "netsim: " << parsed.error().message << "\n"
                  << "Try 'netsim --help'.\n";
        return ExitBadInput;
    }
    switch (parsed.value().action) {
        case netsim::cli::Action::Help:
            std::cout << netsim::cli::help_text();
            return netsim::cli::ExitSuccess;
        case netsim::cli::Action::Version:
            std::cout << netsim::cli::version_text();
            return netsim::cli::ExitSuccess;
        case netsim::cli::Action::Run:
            return run(parsed.value().run);
    }
    return ExitBadInput;
}
