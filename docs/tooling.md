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

```sh
cmake --preset debug          # configure
cmake --build --preset debug  # build
ctest --preset debug          # test
```

Each preset exists as configure, build and test preset with the same name.
A future `emscripten` preset is sketched in the `$comment` at the top of the file.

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
  checks that Catch2's macros trigger.
- `.clangd` — removes sanitizer flags from what clangd sees. On Windows, clang rejects
  ASan combined with the MSVC debug runtime, which would show a false error in every file.
  To run clang-tidy from the terminal, point it at the release build:
  `clang-tidy -p build/release <files>`.
- `.editorconfig` — UTF-8, LF, 4 spaces, final newline, for any editor.
- `.gitattributes` — stores text files with LF so Windows and Linux checkouts match.

## Continuous integration

`.github/workflows/ci.yml` runs the `ci` preset (configure, build, test) on every push to
`main` and every pull request, on three configurations: Linux GCC, Linux Clang and
Windows MSVC.
