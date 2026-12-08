# CLAUDE.md

## Project

`network-simulation` is a tool for designing computer networks and learning how they work:
SolidWorks or AutoCAD, but for networks (docs/decisions/0004). Users build networks
(hosts, switches, routers, ARP, IP, TCP, DNS), run them and inspect every layer. The
simulation follows Kurose and Ross, *Computer Networking: A Top-Down Approach*, plus other
sources. It may have game-like elements, but it is **not a game**. **Protocol realism is
the main differentiator: behavior must match what Wireshark would show.**

## Working with the user

- Talk to the user in **Portuguese**. Everything in the repository is in **English**:
  code, identifiers, comments, commit messages, README, docs, this file.
- The user is a CS student (4th semester), comfortable with Python and C, a **beginner in
  modern C++ and graphics programming**. Explain what is being done and why; don't just
  hand over code.
- Show a plan and wait for approval before larger changes. Point out decisions that look
  bad and explain why.
- Small commits with clear messages (Conventional Commits style: `feat(core): ...`).
  **Ask before pushing.**

## Architecture (current direction — see docs/decisions/)

The project is in an early phase: these decisions and the docs reflect the current plan
and may change. Treat them as defaults, not as untouchable rules; propose changes when
something doesn't fit.

1. **core** (`core/`, target `netsim_core`, alias `netsim::core`, namespace `netsim`):
   pure C++20 simulation library. No window, graphics or engine. **Deterministic**: same
   input + same seed => same result, on every platform. Testable from the terminal.
2. **Presentation** (future): the design tool's UI on SDL3, OpenGL 3.3 and Dear ImGui
   (editor, inspectors, diagrams). Must also build for WebAssembly (Emscripten).

The core **never** depends on the presentation layer.

Determinism rules for the core (docs/decisions/0003):
- Use the project's own PRNG (to be written); never `std::*_distribution` or `rand()`.
- Never let results depend on `std::unordered_*` iteration order or pointer values.
- Simulated time is a discrete integer clock, never wall-clock time.
- Avoid floating point in simulation state.

## Conventions

- C++20 written as a **C-like subset**, no compiler extensions, no hand-written assembly
  (docs/decisions/0006): plain structs and free functions, **no exceptions** (errors are
  returned as values; the build passes `-fno-exceptions` / `/EHs-c-`), no `dynamic_cast`,
  restrained templates, no raw `new`/`delete`. Tests keep exceptions for Catch2.
- Naming: `snake_case` for functions/variables/namespaces, `CamelCase` for types and named
  constants (`constexpr`, namespace-scope `const`), private members end in `_`, macros
  `NETSIM_UPPER_CASE` (enforced by `.clang-tidy`).
- Format with `.clang-format` (4 spaces, 100 columns).
- Public headers: `core/include/netsim/*.hpp`, included as `<netsim/...>`.
- Dependencies only via CMake `FetchContent` with a **pinned** tag/version.
- Strong warnings on our targets (`netsim_set_project_options()` in
  `cmake/CompilerWarnings.cmake`); warnings are errors only in the `ci` preset.

## Build and test

Windows: use a Developer PowerShell for VS (MSVC on PATH). Toolchain on the dev machine:
VS Build Tools 2026 (MSVC), CMake 4.x, Ninja, LLVM (clangd/clang-format/clang-tidy).

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/bin/netsim
```

Presets: `debug` (ASan, + UBSan on GCC/Clang), `release` (RelWithDebInfo), `ci` (debug +
warnings as errors). Binaries land in `build/<preset>/bin/`. CI (GitHub Actions) runs the
`ci` preset on Linux GCC, Linux Clang and Windows MSVC.

## Documentation

`docs/` holds general project documentation (overview, tooling) and architecture decision
records in `docs/decisions/`. Add a new ADR when making an architectural decision.
