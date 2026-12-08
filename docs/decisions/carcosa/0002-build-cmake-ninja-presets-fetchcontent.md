# ADR-0002: Build: CMake, Ninja, presets and FetchContent

- **Status:** Proposed
- **Date:** 2026-11-26

## Context

The engine must build on Windows, macOS, Linux and later the web (Emscripten), be consumable by
games as a dependency, give editors a compilation database for code intelligence, and pull in
third-party libraries reproducibly.

## Options considered

### Build system

- **CMake:** the de facto standard; every library we need supports it; editors and CI understand
  it. Cons: its language is old and quirky.
- **Meson:** cleaner language. Cons: fewer libraries ship Meson support; smaller ecosystem.
- **Premake / xmake:** simple. Cons: niche; games consuming us would have to adopt them too.

### Generator

- **Ninja:** fast, identical on every OS, works with every compiler. Cons: one more tool to install.
- **Platform defaults (Visual Studio, Makefiles, Xcode):** no extra tool. Cons: different behavior
  per OS, slower.

### Dependencies

- **FetchContent:** built into CMake, no extra tool; versions pinned in our own CMake files.
  Cons: every dependency is built from source in every build folder (slower first builds).
- **vcpkg / Conan:** binary caching, large catalogs. Cons: extra tool and concepts to learn.
- **Git submodules:** simple. Cons: easy to get out of sync; awkward for consumers.

## Decision

- **CMake + Ninja**, configured through **CMakePresets.json**, so every machine and CI use the same
  named configurations (`cmake --workflow --preset debug`).
- Minimum CMake version: **3.28** (the version shipped by Ubuntu 24.04).
- **FetchContent** for dependencies, pinned by release tarball URL plus SHA256 hash
  (`URL` + `URL_HASH`), all declared in `cmake/CarcosaDependencies.cmake`. A hash guarantees the
  downloaded bytes are exactly the ones we reviewed, and tarballs download faster than Git clones.
- Add each dependency only when a module needs it. Revisit vcpkg if we pass about ten.
- **Clang is the primary compiler.** On Windows we use the `clang++` driver (GNU-style flags), not
  `clang-cl`, so warning and sanitizer flags are identical on every OS.
- CI builds with **Clang, GCC and MSVC** (see ADR-0007). The primary compiler must be in CI too.
- `CMAKE_EXPORT_COMPILE_COMMANDS=ON` in every preset, for clangd.

## Consequences

- Engine options for tests and samples default to on only when carcosa is the top-level project
  (`PROJECT_IS_TOP_LEVEL`), so games that consume carcosa do not build our tests.
- Warning flags are attached to our targets as `PRIVATE`, never globally, so consumers and
  third-party code are not affected by our strictness.
- First builds download and compile dependencies; later builds reuse them.

## Revisit when

- The dependency count passes about ten, or first-build times become a real problem (consider
  vcpkg or a shared FetchContent cache).
