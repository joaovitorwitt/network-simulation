# network-simulation

A tool for designing computer networks and learning how they work, in the spirit of
SolidWorks or AutoCAD but for networks. Users build a network (hosts, switches, routers,
links, addresses, routes, services), run it, and inspect every frame and packet on every
layer: Ethernet, ARP, IP, TCP, DNS and more. The simulation follows Kurose and Ross,
*Computer Networking: A Top-Down Approach*, and other sources. Protocol realism is the core
feature: what happens on a simulated wire should match what you would see in Wireshark.

This repository currently contains the **core** simulation library (pure C++20, no
graphics), the **engine** the graphical tool will be built on (SDL3, OpenGL 3.3, Dear
ImGui, yyjson, stb), a small command-line app, the first window of the design tool and the
test suites. See [docs/](docs/README.md) for how the project is organized and why.

## Requirements

| Tool | Version | Notes |
|---|---|---|
| C++ compiler | MSVC 19.4x+ (VS Build Tools 2022/2026), GCC 13+ or Clang 17+ | C++20 |
| CMake | 3.31+ | uses `CMakePresets.json` v10 |
| Ninja | any recent | the build generator for all presets |
| LLVM tools | optional | `clangd`, `clang-format`, `clang-tidy` for editing |

SDL3, Dear ImGui, yyjson and Catch2 are downloaded automatically by CMake (pinned versions,
checked by SHA256) the first time you configure.

**Linux** also needs SDL3's development packages:

```sh
sudo apt-get install -y ninja-build pkg-config libx11-dev libxext-dev libxrandr-dev \
  libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
  libwayland-dev libdecor-0-dev libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev \
  libdrm-dev libgbm-dev libdbus-1-dev libudev-dev libasound2-dev libpulse-dev \
  libpipewire-0.3-dev
```

On Windows you can also build for Linux: see
[Windows with WSL2](docs/tooling.md#windows-with-wsl2).

## Build, run and test

> **Windows:** run these commands from a **Developer PowerShell for VS** (Start menu),
> which puts the MSVC compiler on `PATH`. Inside VS Code, the CMake Tools extension
> does this for you.

```sh
cmake --preset debug          # configure into build/debug
cmake --build --preset debug  # compile
ctest --preset debug          # run the tests

./build/debug/bin/netsim           # run the CLI (netsim.exe on Windows)
./build/debug/bin/netsim-designer  # open the design tool
```

| Preset | What it is |
|---|---|
| `debug` | Debug build with AddressSanitizer (+ UndefinedBehaviorSanitizer on GCC/Clang) |
| `release` | Optimized build with debug info |
| `ci` | `debug` + warnings treated as errors (what GitHub Actions runs) |
| `emscripten` | The core and its tests as WebAssembly, run in Node.js; needs emsdk (see `docs/tooling.md`) |

## Repository layout

```
core/           netsim_core: the simulation (public headers in include/netsim/)
design/         netsim_design: the design document and the operations that edit it
engine/         engine::<module> libraries: core, math, platform, render, debug_ui, data
apps/cli/       netsim command-line app
apps/designer/  netsim-designer: the graphical design tool (Dear ImGui, docked panels)
tests/          Catch2 tests (netsim_tests, design_tests, engine_tests) and smoke tests
third_party/    vendored third-party code: glad, stb, the Dear ImGui OpenGL backend shim
assets/         files shipped next to the executables (fonts)
cmake/          CMake helpers: warnings, sanitizers, dependencies, assets
tools/          scripts run by CI (third-party notices check)
docs/           project documentation and architecture decision records
```

The engine was copied once from the owner's carcosa project (v0.1.0) and is maintained
here; see [docs/decisions/0005](docs/decisions/0005-one-time-copy-of-the-carcosa-engine.md).

## License

The source is public to read, but this is not open source: all rights reserved, no license is
granted for now.

Third-party code and fonts keep their own licenses, collected in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt), which ships with the program.
