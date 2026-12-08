# 0002. C++20 with CMake presets, Ninja and pinned FetchContent dependencies

- Status: Accepted; amended by [0005](0005-one-time-copy-of-the-carcosa-engine.md) and
  [0006](0006-cpp20-c-like-subset-without-exceptions.md)
- Date: 2026-11-11

## Context

The tool ships natively (Windows first) and in the browser. It needs
predictable performance and direct control over memory layout, which matters when
modelling packets as bytes. The developer works on Windows; CI must cover Linux too.

## Decision

- **C++20**, standard mode only (no compiler extensions), no hand-written assembly.
- **CMake** as the build description, with **CMakePresets.json** (schema v10, CMake ≥ 3.31)
  for named configurations: `debug` (with sanitizers), `release`, `ci`.
- **Ninja** as the generator on every platform, so builds behave the same everywhere.
- **MSVC** on Windows, **GCC and Clang** on Linux in CI.
- Third-party code only through **FetchContent with a pinned version**, never "latest".
  Since [0005](0005-one-time-copy-of-the-carcosa-engine.md): pinned by URL and SHA256 in
  `cmake/Dependencies.cmake`, plus small vendored code in `third_party/`.
- Strong warnings on our own targets; warnings become errors only in CI, so local
  experiments are not blocked but nothing with warnings gets merged.

## Consequences

- One command line (`cmake --preset X`) works the same in the terminal, VS Code and CI.
- On Windows, the build must run inside the MSVC developer environment.
- Upgrading a dependency is an explicit commit that changes its tag.
- Testing three compilers catches non-portable code early, before the Emscripten port.
