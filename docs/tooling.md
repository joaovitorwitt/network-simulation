# Tooling

## Toolchain

| Tool | Role |
|---|---|
| **MSVC** (VS Build Tools) | Compiler on Windows, the main desktop platform |
| **GCC / Clang** | Compilers on Linux (CI); Clang will also be the base of Emscripten |
| **CMake** | Describes the build (targets, dependencies, options) independent of compiler |
| **Ninja** | Fast build executor that CMake generates files for |
| **clangd** | Language server: completion, go-to-definition, inline errors in VS Code |
| **clang-format** | Automatic formatting (`.clang-format`) |
| **clang-tidy** | Static analysis / lint (`.clang-tidy`), run through clangd while editing |

## CMake presets

`CMakePresets.json` stores named configurations so nobody has to remember long
command lines. Each preset builds into its own folder, `build/<preset>/`.

| Preset | Build type | Sanitizers | Warnings as errors |
|---|---|---|---|
| `debug` | Debug | ASan (+ UBSan on GCC/Clang) | no |
| `release` | RelWithDebInfo | no | no |
| `ci` | Debug | ASan (+ UBSan on GCC/Clang) | yes |
| `emscripten` | Debug, WebAssembly | no | yes |

```sh
cmake --preset debug          # configure
cmake --build --preset debug  # build
ctest --preset debug          # test
```

Each preset exists as configure, build and test preset with the same name.

### WebAssembly (`emscripten` preset)

The core must stay portable to the browser ([decisions/0014](decisions/0014-version-1-ships-as-a-web-editor.md)).
The `emscripten` preset **cross-compiles** the core and `netsim_tests` to WebAssembly: the
compiler runs on this machine but produces code for another platform (wasm32, with 32-bit
pointers). CTest runs the result in Node.js. Only the core is built: no engine module, no
apps, no `engine_tests` (`NETSIM_BUILD_ENGINE_TESTS=OFF`), so nothing but Catch2 is
downloaded.

The preset uses Emscripten's **toolchain file**, a CMake script read before anything else
that says which compiler, linker and target system to use. Emscripten's also sets
`CMAKE_CROSSCOMPILING_EMULATOR` to Node.js, which is how CTest runs a `.js` + `.wasm`
test program.

The core keeps `-fno-exceptions`; the tests and Catch2 get `-fexceptions` when compiling
and linking, because Emscripten cannot catch exceptions without it
(`netsim_enable_exceptions()` in `cmake/CompilerWarnings.cmake`). `tests/exceptions_test.cpp`
checks that catching works on every platform.

To run it locally (Linux or WSL), install the pinned SDK once with emsdk:

```sh
git clone https://github.com/emscripten-core/emsdk.git ~/emsdk
~/emsdk/emsdk install 7.0.5 && ~/emsdk/emsdk activate 7.0.5
source ~/emsdk/emsdk_env.sh     # sets EMSDK and PATH, in every new shell
cmake --preset emscripten && cmake --build --preset emscripten && ctest --preset emscripten
```

### Sanitizers

- **AddressSanitizer** detects invalid memory use (buffer overflow, use-after-free) at
  run time. Very relevant here: protocol code reads and writes byte buffers constantly.
- **UndefinedBehaviorSanitizer** detects undefined behavior (signed overflow, bad shifts,
  misaligned reads). MSVC does not have it, so it runs on Linux in CI.

On Windows, the ASan runtime DLL is copied into `build/<preset>/bin/` so the programs run
outside a Developer Prompt too.

### Warnings

`cmake/CompilerWarnings.cmake` defines `netsim_set_project_options(<target>)`, applied to
every library and app we own (not to third-party code): C++20, the warning set, and no C++
exceptions ([decisions/0006](decisions/0006-cpp20-c-like-subset-without-exceptions.md)).
Test executables use `netsim_set_test_options(<target>)` instead, which keeps exceptions
on for Catch2. It enables `/W4` on MSVC and
`-Wall -Wextra -Wpedantic` plus conversion and shadowing warnings on GCC/Clang.
Conversion warnings matter for this project because protocol fields have exact widths
(a 16-bit port, a 32-bit sequence number) and silent truncation is a real bug.

## Windows: the developer environment

MSVC needs environment variables (`PATH`, `INCLUDE`, `LIB`) that a normal terminal does
not have. Either open **Developer PowerShell for VS** from the Start menu, or work inside
VS Code, where CMake Tools loads that environment automatically.

## VS Code

- `.vscode/extensions.json` — recommended extensions: clangd, CMake Tools, C/C++ (only for
  its debugger), EditorConfig, GitHub Actions.
- `.vscode/settings.json` — CMake Tools always uses the presets; clangd reads
  `build/debug/compile_commands.json`; Microsoft IntelliSense is disabled so it does not
  fight with clangd; format on save.
- `.vscode/launch.json` — debug the CLI or the tests (`--break` stops at the first failing
  assertion). Build the `debug` preset first.

## Code style and quality files

- `.clang-format` — LLVM style with 4-space indent and 100 columns; includes grouped as
  project / third-party / standard library.
- `.clang-tidy` — bug-finding, modernization, performance and readability checks, minus
  the noisy ones; also enforces the naming convention. `tests/.clang-tidy` relaxes a few
  checks that Catch2's macros trigger. One configuration covers the whole repository,
  engine included; the comment at its top says why each disabled check is off. A
  `NOLINT` is allowed only with the reason written next to it.
  When using `clang-tidy --fix`, review the result and build both `debug` and `release`:
  the fixes follow the configuration they were computed in (`build/release` turns
  assertions off, so includes used only by assertion code look unused), and
  `readability-trailing-comma` in LLVM 23 misreads `.field = {},` and can break the code.
- `.clangd` — removes sanitizer flags from what clangd sees. On Windows, clang rejects
  ASan combined with the MSVC debug runtime, which would show a false error in every file.
  To run clang-tidy from the terminal, point it at the release build:
  `clang-tidy -p build/release <files>`.
- `.editorconfig` — UTF-8, LF, 4 spaces, final newline, for any editor.
- `.gitattributes` — stores text files with LF so Windows and Linux checkouts match.

### What the CI's clang-tidy catches

CI runs clang-tidy from LLVM 23. An older one (Ubuntu 24.04's clang-tidy is 18) misses these
checks, so CI fails on code that passed locally. Write the code this way from the start:

| Check | Write |
|---|---|
| `readability-trailing-comma` | Every braced list split over lines ends with a comma: `Error{...}`, `std::array{...}`, `x.bytes = {...}`, `for (x : {...})`, struct initializers, even inside `// clang-format off`. For a message built from several pieces, build the string in a local first, then `return Error{message};`. In loops, use a `constexpr std::array` with a final comma. |
| `readability-math-missing-parentheses` | `(3 * Second) - 1`, not `3 * Second - 1`. |
| `modernize-use-string-view` | A function that only returns literals returns `std::string_view`; wrap it in `std::string{...}` before `+` (`string + string_view` arrives in C++26). |
| `modernize-use-ranges` | `std::ranges::sort`, `std::ranges::lower_bound` and so on, with `<functional>` for `std::ranges::less`. |
| `bugprone-unchecked-optional-access` | An `optional` is not "checked" by `NETSIM_CORE_ASSERT` or Catch2's `REQUIRE`: use `if (x)`, or `value_or(...)` in tests. A call between `has_value()` and the access also loses the check. |
| `bugprone-signed-bitwise` | `unsigned{v} >> 8U`: a `uint16_t` is promoted to `int`. ImGui's flags are `int`: wrap their use in `NOLINTBEGIN/END` with the reason. |
| `bugprone-throwing-static-initialization` | No global `const std::vector` in tests: a `constexpr std::array` and a helper that copies it. |
| `bugprone-suspicious-stringview-data-usage` | Keep `sv.data()` in a local before passing it to `std::from_chars`. |
| `misc-include-cleaner` | Include what you use: `<catch2/catch_message.hpp>` for `INFO`, `<utility>` for `std::move`, `<vector>` for `std::erase_if`. For `std::get` on a variant it wants `<utility>`, not `<variant>`. |
| `performance-*` | `s += ' '` (one char); `starts_with('-')`; `reserve` before `push_back` in a loop; enums `: std::uint8_t`. |
| `readability-trivial-switch`, `readability-redundant-nested-if` | An `if` instead of a one-case `switch`; join nested `if`s with `&&`. |
| `readability-use-concise-preprocessor-directives` | `#ifdef X`, not `#if defined(X)`. |

Running the local clang-tidy before pushing still catches most of the rest
(`misc-const-correctness`, `bugprone-implicit-widening-of-multiplication-result`):
`clang-tidy -p <build folder> <files>`.

Catch2 has two traps of its own: `REQUIRE_FALSE` inside a loop sets off
`clang-analyzer-optin.core.EnumCastOutOfRange` in Catch2's header (write `REQUIRE(!x)`; the same
happens with `CHECK_FALSE` at the end of a helper with several checks), and a
test name that starts with `--` breaks `catch_discover_tests`.

## Continuous integration

`.github/workflows/ci.yml` runs the `ci` preset (configure, build, test) on every push to
`main` and every pull request, on three configurations: Linux GCC, Linux Clang and
Windows MSVC. On Linux it first installs SDL3's development packages. A separate job runs
`cmake -P tools/check-notices.cmake`, which fails when a dependency, a `third_party/`
folder or a font has no license entry in `THIRD_PARTY_NOTICES.txt`. The "WebAssembly" job
installs the pinned emsdk (cached), then configures, builds and tests the `emscripten`
preset, so `netsim_tests` and `design_tests` run in Node.js.

The Linux GCC job also installs `tshark`, Wireshark's command-line version, and configures
with `NETSIM_REQUIRE_TSHARK=ON`, so the `tshark_*` tests run there and are never skipped.
`write_test_captures` writes pcap files from simulated runs, and
`tools/check-capture-with-tshark.cmake` opens each one with `tshark`: the right number of
frames, none malformed, every checksum correct. Files with a deliberately broken checksum
prove the check notices one. Elsewhere these tests are skipped when `tshark` is not on the
`PATH`. To check another file, call `netsim_add_tshark_test()` in `tests/CMakeLists.txt`.

The `quality` job ("Format and clang-tidy", Ubuntu 24.04) checks the code in `core/`, `design/`,
`engine/`, `apps/` and `tests/`; the workflow lists those folders once, in `LINT_DIRS`.
It runs `clang-format --dry-run -Werror` on every `.cpp` and `.hpp` file, then configures
the `release` preset with Clang (no sanitizer flags) and runs `clang-tidy` on every `.cpp`
file with all warnings as errors. Both tools are installed from PyPI with pinned versions,
because other LLVM versions format and diagnose differently; update them together with the
LLVM on the development machine.

Every job that configures CMake caches the FetchContent downloads in `.deps/`, keyed by
operating system, compiler and the hash of `cmake/Dependencies.cmake`. Only the downloaded
archives (`.deps/*-tmp`) are cached: CMake checks their SHA256 and unpacks them again, and
compiled objects are not cached. The configure log shows download progress for every file
fetched, so a run with a warm cache shows none.

The engine tests run headless: CI machines have no GPU, so they check what works without
one (math, text layout, failures reported as errors). Drawing itself is checked by running
the programs.

### Compiler differences

Each CI configuration has warnings the others lack. The ones met so far:

- **GCC** `-Wmissing-field-initializers`: a struct built with designated initializers
  (`App{.platform = ...}`) needs every member to have a default (`= {}`, `= std::nullopt`).
  When clang-tidy then calls that default redundant, keep it with a `NOLINT` and the reason.
- **Clang** `-Wdouble-promotion`: a `float` passed where a `double` is expected, as in Catch2's
  `WithinAbs(x, ...)`; write `static_cast<double>(x)`.
- **MSVC** C4702 (unreachable code): code after a helper that ends in Catch2's `FAIL()`.
- **WebAssembly** (32-bit pointers): indexing a vector with a `uint64_t` gives
  `-Wshorten-64-to-32` (cast to `std::size_t`), and the memory is a fixed 16 MB, so a test
  that builds megabytes of text runs out.
  `size_t` has 32 bits there, so build the `emscripten` preset locally (from WSL, below)
  before pushing code that mixes `std::uint64_t` with sizes or indices.
- A comment line that ends in `\` continues onto the next line (`-Wcomment`): watch ASCII
  diagrams.

To see Clang's warnings before CI does, configure a second build with Clang:
`cmake -S . -B <folder> --preset ci -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang`.

## Dependencies

`cmake/Dependencies.cmake` declares every downloaded dependency (Catch2, SDL3, Dear ImGui,
yyjson) with a release URL and its SHA256, so a changed download fails the build. Nothing
is downloaded until a `CMakeLists.txt` calls `FetchContent_MakeAvailable(<name>)`. The
engine modules that need downloads can be turned off (`NETSIM_BUILD_PLATFORM`,
`NETSIM_BUILD_RENDER`, `NETSIM_BUILD_DEBUG_UI`, `NETSIM_BUILD_DATA`). The file's header
explains how to update a dependency.

## Windows with WSL2

Windows Smart App Control can block freshly built executables. WSL2 runs the Linux build,
including its windows, without turning that protection off.

### Install

1. In an administrator PowerShell, run `wsl --install --no-distribution` and restart the PC.
2. **Before installing the distribution**, create `%UserProfile%\.wslconfig`. The disk size
   only applies to distributions created afterwards; the default is 1 TB.

   ```ini
   [wsl2]
   defaultVhdSize=40GB
   memory=8GB
   ```

3. Run `wsl --install -d Ubuntu-24.04` and create the Linux user.
4. Inside Ubuntu, install the packages:

   ```sh
   sudo apt-get update
   sudo apt-get install -y ca-certificates gpg wget git build-essential clang clangd \
     clang-format clang-tidy ninja-build mesa-utils
   ```

   then the SDL3 list from the [README](../README.md#requirements).

5. Ubuntu 24.04 ships a CMake older than 3.31, so install it from Kitware's apt repository:

   ```sh
   wget -qO- https://apt.kitware.com/keys/kitware-archive-latest.asc | gpg --dearmor |
     sudo tee /usr/share/keyrings/kitware-archive-keyring.gpg >/dev/null
   echo 'deb [signed-by=/usr/share/keyrings/kitware-archive-keyring.gpg] https://apt.kitware.com/ubuntu/ noble main' |
     sudo tee /etc/apt/sources.list.d/kitware.list
   sudo apt-get update && sudo apt-get install -y cmake
   ```

6. Clone into the Linux home folder, not `/mnt/c`, which is much slower, and build with the
   commands from the README (`cmake --preset debug`, then build and `ctest`).

In VS Code, use the WSL extension to open the Linux folder, and install clangd and CMake
Tools on the WSL side.

### File dialogs

The designer's Open, Save As and Export dialogs come from the operating system, through
SDL. On Linux SDL asks a desktop portal (`xdg-desktop-portal`) first and then the `zenity`
program. WSL2 has neither, so without one of them the designer shows "could not show the
file dialog" instead. Install zenity once:

```sh
sudo apt-get install -y zenity
```

### Building the Windows clone from WSL

When the clone lives on Windows (`C:\dev\network-simulation`) and Smart App Control blocks the
test programs there, WSL can build and test the same files, with the build folder in Linux,
where it is fast:

```sh
cd /mnt/c/dev/network-simulation
cmake --preset ci -B ~/build-netsim/ci
cmake --build ~/build-netsim/ci
ctest --test-dir ~/build-netsim/ci --output-on-failure
clang-tidy -p ~/build-netsim/ci <files>
```

The same works for the `debug` and `emscripten` presets (for the latter, run
`source ~/emsdk/emsdk_env.sh` first). Format and commit on Windows, with the clang-format
version CI uses, so line endings and formatting match.

### tshark without sudo

The `tshark_*` tests are skipped without `tshark`. To run them without installing Wireshark
system-wide, download `tshark` and its libraries with `apt-get download`, unpack each with
`dpkg-deb -x <package>.deb ~/tshark-local/root`, and write a wrapper:

```sh
#!/bin/sh
R=$HOME/tshark-local/root
export LD_LIBRARY_PATH=$R/usr/lib/x86_64-linux-gnu
exec $R/usr/bin/tshark "$@"
```

Then configure with `-DNETSIM_TSHARK=$HOME/tshark-local/tshark`. The same folder has
`text2pcap`, which turns a hex dump back into a capture.

### Screenshots

[screenshots.md](screenshots.md) explains how to record the designer from a script on WSL.

### Check

- `df -h /` shows the 40 GB limit.
- `glxinfo -B` reports OpenGL 3.3 or newer. It may render on the CPU (`llvmpipe`);
  `GALLIUM_DRIVER=d3d12 glxinfo -B` shows whether the graphics card is usable.

### Disk space and memory

The memory of the WSL2 virtual machine is limited by `memory` above; `wsl --shutdown`
releases it at once.

The disk file (`ext4.vhdx`) grows but does not shrink when files are deleted. `rm -rf build`
frees space inside Linux; to give it back to Windows, compact the file. Do not turn on sparse
disks, which are experimental.

1. Back up first: `wsl --shutdown`, then `wsl --export Ubuntu-24.04 D:\backup\ubuntu.tar`
   (any folder with enough space).
2. Inside Ubuntu, run `sudo fstrim -av`, then `wsl --shutdown` from PowerShell.
3. Find the disk file:

   ```powershell
   (Get-ChildItem HKCU:\Software\Microsoft\Windows\CurrentVersion\Lxss | Where-Object { $_.GetValue("DistributionName") -eq 'Ubuntu-24.04' }).GetValue("BasePath") + "\ext4.vhdx"
   ```

4. In an administrator terminal, run `diskpart` and enter, with that path:

   ```text
   select vdisk file="C:\path\to\ext4.vhdx"
   attach vdisk readonly
   compact vdisk
   detach vdisk
   ```

The compaction steps have not been tried on this project's setup yet. See Microsoft's
[disk space](https://learn.microsoft.com/en-us/windows/wsl/disk-space) and
[diskpart compact vdisk](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/compact-vdisk)
pages.
