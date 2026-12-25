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

## Download

Ready-made builds are attached to each [release](https://github.com/joaovitorwitt/network-simulation/releases):
`netsim-<version>-windows-x64.zip` and `netsim-<version>-linux-x64.tar.gz`. Unpack the whole
archive and start `netsim-designer` (`netsim-designer.exe` on Windows) from any folder; keep
the `assets/` folder next to it. Versions below 1.0.0 are marked as pre-releases.
New to the editor? Read the [user guide](docs/guide.md) (also in the archive, and under Help in
the editor).
Feedback, bugs and ideas: **Help > Send feedback** in the editor, or [open an issue](https://github.com/joaovitorwitt/network-simulation/issues/new/choose).

`netsim` (`netsim.exe`) in the archive is the command-line runner, not a window: double-clicking
it only flashes a terminal. Run it from a terminal, for example
`netsim run examples/two-hosts.json --ping PC-1 192.168.1.20`.

- **Windows:** the program is not signed, so Windows shows a warning the first time. On
  "Windows protected your PC" (SmartScreen) click **More info**, then **Run anyway**. If
  Smart App Control is on (the default on a fresh Windows 11), it blocks unsigned programs
  with no such button: turn it off in Windows Security > App & browser control, or use the
  Linux build through WSL2.
- **Linux:** built on Ubuntu 24.04 (x86-64); needs a desktop with OpenGL 3.3 and a few system
  libraries, listed in the archive's `README.txt`.

To build the archive for your platform yourself, from the repository root (Developer
PowerShell for VS on Windows): `cmake -P tools/package-release.cmake`. It prints the archive's
path (under `build/release/package/`). Publishing a release is pushing a tag such as `v0.1.0`.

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

## The command-line app

`netsim` runs a design without a window, so every scenario can be scripted:

```sh
netsim run examples/two-hosts.json --ping PC-1 192.168.1.20 --pcap out.pcap
```

```
    1 0.000000000 02:00:00:00:01:00 -> ff:ff:ff:ff:ff:ff ARP 60 Who has 192.168.1.20? Tell 192.168.1.10
    2 0.000001076 02:00:00:00:02:00 -> 02:00:00:00:01:00 ARP 60 192.168.1.20 is at 02:00:00:00:02:00
    3 0.000002152 192.168.1.10 -> 192.168.1.20 ICMP 98 Echo (ping) request  id=0x0001, seq=1, ttl=64
    4 0.000003532 192.168.1.20 -> 192.168.1.10 ICMP 98 Echo (ping) reply    id=0x0001, seq=1, ttl=64
  ...

PING 192.168.1.20 (192.168.1.20) 56(84) bytes of data.
64 bytes from 192.168.1.20: icmp_seq=1 ttl=64 time=0.004 ms
  ...

--- 192.168.1.20 ping statistics ---
4 packets transmitted, 4 received, 0% packet loss, time 3000ms
rtt min/avg/max/mdev = 0.002/0.002/0.004/0.001 ms
```

- `run <design.json>` loads a design saved by the editor (format: [docs/design-format.md](docs/design-format.md)) and runs it from time zero.
- `--ping <from> <address>` pings from the device named `<from>` and runs until the ping finishes; `--count <n>` sends `<n>` requests (default 4).
- `--pcap <file>` writes the frames to a pcap file that Wireshark opens.
- `--capture <device>:<interface>` (for example `--capture PC-C:eth0`) lists and writes only what that interface saw, as `tcpdump -i` does: each frame once, sent frames at the time they started, received ones at the time they arrived. Without it the frames are those of every cable, so a frame that crosses a switch appears once per cable.
- One line per frame (number, simulated time in seconds, source, destination, protocol, length, info, as tshark prints them), then the results in the style of Linux `ping`.
- Exit status: `0` when every request got its reply, `1` when some did not, `2` for wrong arguments or a file that cannot be used. Errors go to standard error.

`netsim --help` lists the options; `netsim --version` prints the version. The output is the
same, byte for byte, on every platform: a golden test (`tests/data/cli/`) checks it.

## Repository layout

```
core/           netsim_core: the simulation (public headers in include/netsim/)
design/         netsim_design: the design document and the operations that edit it
engine/         engine::<module> libraries: core, math, platform, render, debug_ui, data
apps/cli/       netsim command-line app
apps/designer/  netsim-designer: the graphical design tool (Dear ImGui, docked panels)
examples/       example designs, for the CLI and the editor (File > Examples)
tests/          Catch2 tests (netsim_tests, design_tests, cli_tests, ...), CLI and smoke tests
third_party/    vendored third-party code: glad, stb, the Dear ImGui OpenGL backend shim
assets/         files shipped next to the executables (fonts)
cmake/          CMake helpers: warnings, sanitizers, dependencies, assets
tools/          scripts run by CTest and CI (notices, tshark and CLI checks, release archives), Linux captures, designer recordings
docs/           project documentation and architecture decision records
```

The engine was copied once from the owner's carcosa project (v0.1.0) and is maintained
here; see [docs/decisions/0005](docs/decisions/0005-one-time-copy-of-the-carcosa-engine.md).

## License

The source is public to read, but this is not open source: all rights reserved, no license is
granted for now.

Third-party code and fonts keep their own licenses, collected in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt), which ships with the program.
