# network-simulation

A tool for designing computer networks and learning how they work, in the spirit of
SolidWorks or AutoCAD but for networks. Users build a network (hosts, switches, routers,
links, addresses, routes, services), run it, and inspect every frame and packet on every
layer: Ethernet, ARP, IP, TCP, DNS and more. The simulation follows Kurose and Ross,
*Computer Networking: A Top-Down Approach*, and other sources. Protocol realism is the core
feature: what happens on a simulated wire should match what you would see in Wireshark.

This repository currently contains the **core** simulation library (pure C++20, no
graphics), a small command-line app and the test suite. See [docs/](docs/README.md) for
how the project is organized and why.

## Requirements

| Tool | Version | Notes |
|---|---|---|
| C++ compiler | MSVC 19.4x+ (VS Build Tools 2022/2026), GCC 13+ or Clang 17+ | C++20 |
| CMake | 3.31+ | uses `CMakePresets.json` v10 |
| Ninja | any recent | the build generator for all presets |
| LLVM tools | optional | `clangd`, `clang-format`, `clang-tidy` for editing |

Catch2 is downloaded automatically by CMake (pinned version) the first time you configure.

## Build, run and test

> **Windows:** run these commands from a **Developer PowerShell for VS** (Start menu),
> which puts the MSVC compiler on `PATH`. Inside VS Code, the CMake Tools extension
> does this for you.

```sh
cmake --preset debug          # configure into build/debug
cmake --build --preset debug  # compile
ctest --preset debug          # run the tests

./build/debug/bin/netsim      # run the CLI (netsim.exe on Windows)
```

| Preset | What it is |
|---|---|
| `debug` | Debug build with AddressSanitizer (+ UndefinedBehaviorSanitizer on GCC/Clang) |
| `release` | Optimized build with debug info |
| `ci` | `debug` + warnings treated as errors (what GitHub Actions runs) |

## Repository layout

```
core/        netsim_core library: public headers in include/netsim/, sources in src/
apps/cli/    netsim command-line app
tests/       Catch2 tests
cmake/       CMake helper modules (warnings, sanitizers)
docs/        project documentation and architecture decision records
```

## License

Private repository. All rights reserved; no open source license for now.
